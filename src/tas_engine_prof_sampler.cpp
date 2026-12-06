#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

#if TAS_DEV_TOOLS
namespace engine_detail {
namespace {

bool ProfReadU64SEH(std::uintptr_t addr, std::uint64_t& out) noexcept {
    out = 0ULL;
    if (addr < 0x10000ULL || (addr & 0x7ULL) != 0ULL) return false;
    __try {
        out = *reinterpret_cast<const volatile std::uint64_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0ULL;
        return false;
    }
}

bool ProfCodeMatchesSEH(std::uintptr_t addr, const std::uint8_t* bytes, std::size_t len) noexcept {
    if (addr < 0x10000ULL || !bytes || len == 0U) return false;
    __try {
        return std::memcmp(reinterpret_cast<const void*>(addr), bytes, len) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Follows up to 3 `E9 rel32` thunks that stay inside [exeBase, exeEnd).
// Stops immediately if `fn == stopAt` so an installed detour at the target body is NOT followed out to our relay.
std::uintptr_t ProfFollowJmpThunksSEH(std::uintptr_t fn, std::uintptr_t exeBase, std::uintptr_t exeEnd,
                                      std::uintptr_t stopAt = 0U) noexcept {
    __try {
        for (int i = 0; i < 3; ++i) {
            if (fn < exeBase || fn + 5U > exeEnd) return 0U;
            if (stopAt != 0U && fn == stopAt) return fn;
            const std::uint8_t op = *reinterpret_cast<const volatile std::uint8_t*>(fn);
            if (op != 0xE9U) break;
            const std::int32_t rel = *reinterpret_cast<const volatile std::int32_t*>(fn + 1U);
            fn = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(fn + 5U) + rel);
        }
        return (fn >= exeBase && fn < exeEnd) ? fn : 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0U;
    }
}

// Live vtable target of `[mhMain + slot]->vft[vftOff]`, thunks followed.
std::uintptr_t ProfResolveVcallSEH(std::uintptr_t mhMain, std::uint32_t slot, std::uint32_t vftOff,
                                   std::uintptr_t exeBase, std::uintptr_t exeEnd,
                                   std::uintptr_t stopAt = 0U) noexcept {
    if (!IsUserPtr(mhMain)) return 0U;
    std::uintptr_t ent = 0U;
    __try {
        const std::uintptr_t obj = *reinterpret_cast<const volatile std::uintptr_t*>(mhMain + slot);
        if (!IsUserPtr(obj)) return 0U;
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(obj);
        if (vft < exeBase || vft >= exeEnd) return 0U;
        ent = *reinterpret_cast<const volatile std::uintptr_t*>(vft + vftOff);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0U;
    }
    return ProfFollowJmpThunksSEH(ent, exeBase, exeEnd, stopAt);
}

bool ProfReadRenderInfoSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd,
                           bool& outBusy, float& outWaitMs) noexcept {
    outBusy   = false;
    outWaitMs = 0.0f;
    if (!exeBase || exeBase + addr::kRvaSMhRenderPtr + sizeof(std::uintptr_t) > exeEnd) return false;
    __try {
        const std::uintptr_t r = *reinterpret_cast<const volatile std::uintptr_t*>(exeBase + addr::kRvaSMhRenderPtr);
        if (!IsUserPtr(r)) return false;
        outBusy   = (*reinterpret_cast<const volatile std::uint8_t*>(r + addr::kOffRenderBusy) != 0U);
        outWaitMs = *reinterpret_cast<const volatile float*>(r + prof::kOffRenderGameWaitMs);
        if (!std::isfinite(outWaitMs)) outWaitMs = 0.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Reads the game's own per-move-line QPC-µs (0x14221B333) for lines that ran this frame.
bool ProfReadMoveLinesSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, prof::FrameExtras& ex) noexcept {
    ex.lineCount     = 0U;
    ex.lineValidMask = 0ULL;
    if (!exeBase || exeBase + addr::kRvaSMhUnitPtr + sizeof(std::uintptr_t) > exeEnd) return false;
    __try {
        const std::uintptr_t unit = *reinterpret_cast<const volatile std::uintptr_t*>(exeBase + addr::kRvaSMhUnitPtr);
        if (!IsUserPtr(unit)) return false;
        std::uint32_t n = *reinterpret_cast<const volatile std::uint32_t*>(unit + prof::kOffUnitMoveLineCount);
        if (n > prof::kMoveLineMax) n = prof::kMoveLineMax;
        for (std::uint32_t i = 0U; i < n; ++i) {
            const std::uintptr_t line  = unit + prof::kOffUnitMoveLines + static_cast<std::uintptr_t>(i) * prof::kMoveLineStride;
            const std::uint32_t  flags = *reinterpret_cast<const volatile std::uint32_t*>(line + prof::kOffMoveLineFlags);
            const std::uintptr_t first = *reinterpret_cast<const volatile std::uintptr_t*>(line + prof::kOffMoveLineFirstUnit);
            if (((flags >> 3U) & 1U) != 0U || first == 0U) continue; // 0x14221AD3D / 0x14221AD45 early-outs
            ex.lineUs[i]      = *reinterpret_cast<const volatile std::uint32_t*>(line + prof::kOffMoveLineMoveUs);
            ex.lineAfterUs[i] = *reinterpret_cast<const volatile std::uint32_t*>(line + prof::kOffMoveLineAfterUs);
            ex.lineUnits[i]   = *reinterpret_cast<const volatile std::uint16_t*>(line + prof::kOffMoveLineUnitCount);
            ex.lineValidMask |= (1ULL << i);
        }
        ex.lineCount = n;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ex.lineCount     = 0U;
        ex.lineValidMask = 0ULL;
        return false;
    }
}

} // namespace

bool ProfReadMainThreadNumSEH(std::uintptr_t mhMain, std::uint32_t& out) noexcept {
    out = 0U;
    if (!IsUserPtr(mhMain)) return false;
    __try {
        out = *reinterpret_cast<const volatile std::uint32_t*>(mhMain + 0xCCU);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uint32_t ProfResolveCalleeAtRaSEH(void* ctx, std::uint32_t raRva) noexcept {
    const auto* c = static_cast<const ProfCalleeCtx*>(ctx);
    if (!c || raRva < 5U) return 0U;
    const std::uintptr_t ra = c->exeBase + raRva;
    if (ra < c->exeBase + 5U || ra > c->exeEnd) return 0U;
    __try {
        if (*reinterpret_cast<const volatile std::uint8_t*>(ra - 5U) != 0xE8U) return 0U;
        const std::int32_t rel = *reinterpret_cast<const volatile std::int32_t*>(ra - 4U);
        const std::uintptr_t tgt = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(ra) + rel);
        if (tgt < c->exeBase || tgt >= c->exeEnd) return 0U;
        return static_cast<std::uint32_t>(tgt - c->exeBase);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0U;
    }
}

std::uintptr_t ProfFollowSingleJumpSEH(std::uintptr_t fn) noexcept {
    if (!IsUserPtr(fn)) return 0U;
    __try {
        if (*reinterpret_cast<const volatile std::uint8_t*>(fn) == 0xE9U) {
            const std::int32_t rel = *reinterpret_cast<const volatile std::int32_t*>(fn + 1U);
            return static_cast<std::uintptr_t>(static_cast<std::intptr_t>(fn + 5U) + rel);
        }
        return fn;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0U;
    }
}

bool ProfResolveUnitDtiNameSEH(std::uintptr_t exeBase,
                               std::uintptr_t exeEnd,
                               std::uintptr_t unit,
                               char outName[64],
                               std::uintptr_t& outVft) noexcept {
    outName[0] = '\0';
    outVft     = 0U;
    if (!IsUserPtr(unit)) return false;
    __try {
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(unit);
        if (!IsUserPtr(vft)) return false;
        outVft = vft;

        std::uintptr_t fn = *reinterpret_cast<const volatile std::uintptr_t*>(vft + addr::kOffUnitVftGetDti);
        fn = ProfFollowSingleJumpSEH(fn);
        std::uintptr_t dti = 0U;
        if (IsUserPtr(fn)) {
            const std::uint8_t b0 = *reinterpret_cast<const volatile std::uint8_t*>(fn + 0U);
            const std::uint8_t b1 = *reinterpret_cast<const volatile std::uint8_t*>(fn + 1U);
            const std::uint8_t b2 = *reinterpret_cast<const volatile std::uint8_t*>(fn + 2U);
            if (b0 == 0x48U && b1 == 0x8DU && b2 == 0x05U &&
                *reinterpret_cast<const volatile std::uint8_t*>(fn + 7U) == 0xC3U) {
                const std::int32_t disp = *reinterpret_cast<const volatile std::int32_t*>(fn + 3U);
                dti = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(fn + 7U) + disp);
            } else if (b0 == 0x48U && b1 == 0xB8U &&
                       *reinterpret_cast<const volatile std::uint8_t*>(fn + 10U) == 0xC3U) {
                dti = *reinterpret_cast<const volatile std::uintptr_t*>(fn + 2U);
            }
        }
        if (IsUserPtr(dti)) {
            const std::uintptr_t namePtr = *reinterpret_cast<const volatile std::uintptr_t*>(dti + addr::kOffDtiName);
            if (mhw_sdk::IsValidUserPtr(namePtr, 0U)) {
                std::size_t k = 0U;
                while (k + 1U < 64U) {
                    const char ch = *reinterpret_cast<const volatile char*>(namePtr + k);
                    if (ch == '\0') break;
                    const auto uch = static_cast<unsigned char>(ch);
                    if (uch < 0x20U || uch >= 0x7FU) {
                        k = 0U;
                        break;
                    }
                    outName[k++] = ch;
                }
                outName[k] = '\0';
                if (k > 0U) return true;
            }
        }
        if (exeBase != 0U && vft >= exeBase && vft < exeEnd) {
            std::snprintf(outName, 64U, "vft+0x%08X", static_cast<unsigned>(vft - exeBase));
        } else {
            std::snprintf(outName, 64U, "vft@0x%llX", static_cast<unsigned long long>(vft));
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outName[0] = '\0';
        return false;
    }
}

void ProfInspectLine15UnitCollSEH(std::uintptr_t exeBase,
                                  std::uintptr_t unit,
                                  std::uintptr_t vft,
                                  prof::MoveLineCensusLine& cl) noexcept {
    if (!IsUserPtr(unit) || !IsUserPtr(vft) || exeBase == 0U) return;
    __try {
        std::uintptr_t moveFn = *reinterpret_cast<const volatile std::uintptr_t*>(vft + addr::kOffUnitVftMove);
        const std::uintptr_t animalMove = exeBase + addr::kRvaAnimalInstMove;
        const std::uintptr_t modelMove  = exeBase + addr::kRvaMhModelMove;
        if (moveFn != animalMove && moveFn != modelMove) {
            moveFn = ProfFollowSingleJumpSEH(moveFn);
        }
        std::uintptr_t colPtr = 0U;
        bool recognized = false;
        if (moveFn == animalMove) {
            recognized = true;
            colPtr = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffAnimalInstColl);
        } else if (moveFn == modelMove) {
            recognized = true;
            colPtr = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffModelPrimaryColl);
        }
        if (!recognized) return;
        ++cl.collCheckedUnits;
        if (!IsUserPtr(colPtr)) return;
        const std::uint8_t activeFlag = *reinterpret_cast<const volatile std::uint8_t*>(colPtr + addr::kOffObjCollActiveFlag);
        if ((activeFlag & 1U) != 0U) {
            ++cl.activeCollFlagUnits;
            const std::uint32_t nodeCnt = *reinterpret_cast<const volatile std::uint32_t*>(colPtr + addr::kOffObjCollNodeCount);
            if (nodeCnt > 0U && nodeCnt < 4096U) {
                ++cl.activeCollNodeUnits;
                cl.activeCollNodesSum += nodeCnt;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Main-thread-ONLY SEH MoveLine DTI census: snapshots all top 9 MoveLines
// ({6,8,10,12,14,15,19,20,34}), mLateMoveArray (+0xB8) across lines 0..63,
// Line 15 active cpObjCollision + uGimmickModel secondary-field & pure-MT audit,
// and scans lines 0..63 for uWaterWave (vft RVA 0x03523AD0).
bool ProfCaptureMoveLineCensusSEH(std::uintptr_t exeBase,
                                  std::uintptr_t exeEnd,
                                  prof::MoveLineCensusSnapshot& outSnap) noexcept {
    outSnap = prof::MoveLineCensusSnapshot{};
    for (std::size_t ci = 0U; ci < prof::kCensusLineCount; ++ci) {
        outSnap.lines[ci].lineIdx = prof::kCensusTopLines[ci];
    }
    if (!exeBase || exeBase + addr::kRvaSMhUnitPtr + sizeof(std::uintptr_t) > exeEnd) return false;

    const std::uintptr_t waterWaveVft = exeBase + addr::kRvaWaterWaveVft;
    float listenerPos[3]{};
    const bool hasListenerPos = ReadWwiseListenerPosSEH(exeBase, exeEnd, listenerPos);
    __try {
        const std::uintptr_t sUnit = *reinterpret_cast<const volatile std::uintptr_t*>(exeBase + addr::kRvaSMhUnitPtr);
        if (!IsUserPtr(sUnit)) return false;
        std::uint32_t nLines = *reinterpret_cast<const volatile std::uint32_t*>(sUnit + addr::kOffUnitMoveLineCount);
        if (nLines > prof::kMoveLineMax) nLines = prof::kMoveLineMax;
        outSnap.lineCount = nLines;

        for (std::uint32_t i = 0U; i < nLines; ++i) {
            const std::uintptr_t lineOff = static_cast<std::uintptr_t>(i) * addr::kUnitMoveLineStride;
            const std::uintptr_t head    = *reinterpret_cast<const volatile std::uintptr_t*>(sUnit + lineOff + addr::kOffUnitMoveLineHead);
            const std::uint16_t  declCnt = *reinterpret_cast<const volatile std::uint16_t*>(sUnit + lineOff + addr::kOffUnitMoveLineUnitCount);
            const std::uint32_t  lateCnt = *reinterpret_cast<const volatile std::uint32_t*>(sUnit + lineOff + addr::kOffUnitMoveLineLateCount);
            outSnap.lateMoveCounts[i]    = lateCnt;
            prof::MoveLineCensusLine* detailLine = outSnap.FindLine(i);
            if (detailLine) {
                detailLine->lineIdx       = i;
                detailLine->declaredUnits = declCnt;
                detailLine->lateMoveCount = lateCnt;
                detailLine->hasData       = true;
            }
            if (head == 0U) continue;

            std::uintptr_t cur = head;
            std::uint32_t walked = 0U;
            while (cur != 0U && walked < 4096U) {
                if (!IsUserPtr(cur)) break;
                const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(cur);
                if (vft == waterWaveVft) {
                    if (outSnap.waterWaveCounts[i] < 0xFFFFU) ++outSnap.waterWaveCounts[i];
                    ++outSnap.waterWaveTotal;
                    outSnap.waterWaveMask |= (1ULL << i);
                }
                if (detailLine) {
                    char nameBuf[64]{};
                    std::uintptr_t resolvedVft = vft;
                    (void)ProfResolveUnitDtiNameSEH(exeBase, exeEnd, cur, nameBuf, resolvedVft);
                    detailLine->AddClass(nameBuf);
                    if (i == 15U || i == 10U) {
                        if (i == 15U) {
                            ProfInspectLine15UnitCollSEH(exeBase, cur, resolvedVft, *detailLine);
                        }
                        Line15UnitPurityInput pur{};
                        std::uintptr_t rejComp = 0U;
                        if (ReadLine15UnitPuritySEH(exeBase, cur, pur,
                                                    (i == 15U) ? hasListenerPos : false,
                                                    (i == 15U) ? listenerPos : nullptr,
                                                    &rejComp)) {
                            if (i == 15U && pur.kind == Line15UnitKind::GimmickModel) {
                                ++detailLine->gimmickModelTotal;
                                if (pur.compListHead != 0U)    ++detailLine->gimmickModelCompNonNull;
                                if (pur.secondaryCtrl != 0U)   ++detailLine->gimmickModelSecCtrlNonNull;
                                if (pur.preCbCount != 0ULL)    ++detailLine->gimmickModelPreCbNonZero;
                                if (pur.postCbCount != 0ULL)   ++detailLine->gimmickModelPostCbNonZero;
                                if (pur.tailCbCount != 0ULL)   ++detailLine->gimmickModelTailCbNonZero;
                                if (pur.customModeFlag != 0U)  ++detailLine->gimmickModelCustomMode;
                            }
                            if (IsLine15UnitPureForMt(pur)) {
                                ++detailLine->line15PureEligible;
                            } else if (rejComp != 0U) {
                                char compName[64]{};
                                std::uintptr_t compVft = 0U;
                                if (!ProfResolveUnitDtiNameSEH(exeBase, exeEnd, rejComp, compName, compVft)) {
                                    std::snprintf(compName, sizeof(compName), "(badptr)");
                                } else {
                                    const bool knownDirty =
                                        (compVft == exeBase + addr::kRvaCompObjCollisionVft) ||
                                        (compVft == exeBase + addr::kRvaCompChainManagerVft) ||
                                        (compVft == exeBase + addr::kRvaCompBindInstCtrlVft) ||
                                        (compVft == exeBase + addr::kRvaCompBindLightCtrlVft) ||
                                        (compVft == exeBase + addr::kRvaCompWwiseTimelineVft) ||
                                        (compVft == exeBase + addr::kRvaCompConstraintLightCtrlVft);
                                    if (knownDirty) {
                                        const std::size_t n = std::strlen(compName);
                                        if (n + 7U < sizeof(compName)) {
                                            std::memcpy(compName + n, "[dirty]", 8U);
                                        }
                                    }
                                }
                                detailLine->AddRejectedComp(compName);
                            }
                        }
                    }
                }
                ++walked;
                cur = *reinterpret_cast<const volatile std::uintptr_t*>(cur + addr::kOffUnitNext);
            }
            if (detailLine) {
                detailLine->walkedUnits = walked;
                if (cur != 0U) detailLine->truncated = true;
            }
        }
        outSnap.captured = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outSnap.captured = false;
        return false;
    }
}

} // namespace engine_detail

std::uint64_t TasEngine::ProfNow() noexcept {
    LARGE_INTEGER q{};
    ::QueryPerformanceCounter(&q);
    return static_cast<std::uint64_t>(q.QuadPart);
}

bool TasEngine::ProfOnMainThread() const noexcept {
    return static_cast<std::uint32_t>(::GetCurrentThreadId()) == prof_.mainTid.load(std::memory_order_relaxed);
}

void TasEngine::ProfValidateLevel2(std::uintptr_t mhMain) noexcept {
    std::uint32_t okCount = 0U;
    for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
        const prof::Level2Spec& s = prof::kLevel2Specs[i];
        const std::uintptr_t expect = exeBase_ + s.targetRva;
        int hookedBy = -1;
        for (std::size_t h = 0U; h < addr::kHookCount; ++h) {
            if (addr::kHookSpecs[h].rva == s.targetRva && hooks_[h].IsInstalled()) {
                hookedBy = static_cast<int>(h);
                break;
            }
        }
        std::uintptr_t tgt = 0U;
        if (s.mhMainSlot == 0U) {
            tgt = expect;
        } else {
            tgt = ProfResolveVcallSEH(mhMain, s.mhMainSlot, s.vftOff, exeBase_, exeEnd_,
                                      (hookedBy >= 0) ? expect : 0U);
        }
        bool ok = false;
        bool useHookedSlot = false;
        if (tgt != 0U && tgt == expect && expect + s.protoLen <= exeEnd_) {
            if (hookedBy < 0) {
                ok = ProfCodeMatchesSEH(tgt, s.proto, s.protoLen);
            } else {
                const bool hasSlotPublisher =
                    (hookedBy == static_cast<int>(addr::kHookSMhRenderMove)) ||
                    (hookedBy == static_cast<int>(addr::kHookSMhSpeedTreeMove)) ||
                    (hookedBy == static_cast<int>(addr::kHookSMhInstancingV50)) ||
                    (hookedBy == static_cast<int>(addr::kHookSMhWwiseManagerMove));
                const AtomicDetour& d = hooks_[hookedBy];
                const std::size_t plen = d.PatchLen();
                if (hasSlotPublisher && !d.WasChained() && d.MatchesInstalledPatchAtSite() && plen > 0U && plen <= 16U) {
                    const std::size_t headLen = (plen < s.protoLen) ? plen : static_cast<std::size_t>(s.protoLen);
                    const bool headMatch = (std::memcmp(d.OriginalBytes(), s.proto, headLen) == 0);
                    const bool tailMatch = (s.protoLen <= headLen) ||
                        ProfCodeMatchesSEH(tgt + headLen, s.proto + headLen,
                                           static_cast<std::size_t>(s.protoLen) - headLen);
                    ok            = headMatch && tailMatch;
                    useHookedSlot = ok;
                }
            }
        }
        prof_.l2Ok[i]     = ok;
        prof_.l2Hooked[i] = useHookedSlot;
        if (ok) ++okCount;
    }
    for (std::size_t i = 0U; i < prof::kStSiteCount; ++i) {
        prof_.siteL2[i] = static_cast<std::int16_t>(prof::FindLevel2SpecForSite(prof::kStSites[i].raRva));
    }
    // Level-3 (move-line index) needs: sUnit::move level-2 ok, sMhUnit vft+0x48 -> 0x14221ACE0,
    // 0x14221ACE0 prologue (7 pushes + sub 0x70), `lea rbp,[rsp+30h]` and `mov [rbp],rax`.
    static constexpr std::uint8_t kMoveLineProto[16] = {
        0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x70
    };
    static constexpr std::uint8_t kLeaRbp[5]       = { 0x48, 0x8D, 0x6C, 0x24, 0x30 };
    static constexpr std::uint8_t kIdxStore[4]     = { 0x48, 0x89, 0x45, 0x00 };
    static constexpr std::uint8_t kPerLineCall[3]  = { 0xFF, 0x50, 0x48 };
    const int unitSpec = prof::FindLevel2SpecForSite(0x01AF3B92U);
    const bool hook20Installed = ((installedHookMask_.load(std::memory_order_acquire) & (1U << addr::kHookUnitMoveLine)) != 0U);
    if (hook20Installed) {
        // Hook #20 tracks the exact active MoveLine in `prof_.activeMoveLine` with zero stack-offset dependency.
        prof_.lineL3Ok = (unitSpec >= 0 && prof_.l2Ok[unitSpec]);
    } else {
        const std::uintptr_t lineFn = ProfResolveVcallSEH(mhMain, 0xAF8D0U, 0x48U, exeBase_, exeEnd_);
        prof_.lineL3Ok = (unitSpec >= 0 && prof_.l2Ok[unitSpec] &&
                         lineFn == exeBase_ + prof::kRvaUnitMoveLine &&
                         ProfCodeMatchesSEH(lineFn, kMoveLineProto, sizeof(kMoveLineProto)) &&
                         ProfCodeMatchesSEH(exeBase_ + prof::kRvaUnitMoveLine + 0x10U, kLeaRbp, sizeof(kLeaRbp)) &&
                         ProfCodeMatchesSEH(exeBase_ + prof::kRvaUnitMoveLineIdxStore, kIdxStore, sizeof(kIdxStore)) &&
                         ProfCodeMatchesSEH(exeBase_ + prof::kRvaUnitMovePerLineCall, kPerLineCall, sizeof(kPerLineCall)));
    }
    prof_.l2OkCount = okCount;
    prof_.l2Ready.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] prof: level-2 callee frames validated %u/%zu, move-line slot %s",
                   okCount, prof::kLevel2SpecCount, prof_.lineL3Ok ? "ok" : "off");
    }
}

void TasEngine::ProfOnFrameStart(std::uintptr_t mhMain, void* hook0RetSlot) noexcept {
    const std::uint64_t now = ProfNow();
    prof_.mainTid.store(static_cast<std::uint32_t>(::GetCurrentThreadId()), std::memory_order_relaxed);

    // Read main thread's committed stack bounds [StackLimit, StackBase) from x64 NT_TIB
    // (`gs:[0x08]` = StackBase exclusive, `gs:[0x10]` = StackLimit inclusive strictly above PAGE_GUARD).
    // Publish bounds BEFORE `prof_.mainSlot` so the sampler thread never faults on a PAGE_GUARD page.
    const std::uintptr_t stackBase  = static_cast<std::uintptr_t>(__readgsqword(0x08U));
    const std::uintptr_t stackLimit = static_cast<std::uintptr_t>(__readgsqword(0x10U));

    std::uintptr_t s1 = 0U;
    const std::uint64_t expectRa = static_cast<std::uint64_t>(exeBase_ + prof::kRvaHook0ReturnAddress);
    const std::uintptr_t baseSlot = reinterpret_cast<std::uintptr_t>(hook0RetSlot);
    if (stackLimit < stackBase) {
        for (std::uintptr_t off = 0U; off <= 0x200U; off += sizeof(std::uint64_t)) {
            if (baseSlot > UINTPTR_MAX - off) break;
            const std::uintptr_t cand = baseSlot + off;
            if (!prof::IsAddrInStackBounds(cand, sizeof(std::uint64_t), stackLimit, stackBase)) break;
            std::uint64_t ra = 0ULL;
            if (ProfReadU64SEH(cand, ra) && ra == expectRa) {
                s1 = cand;
                break;
            }
        }
    }
    prof_.mainStackBase.store(stackBase, std::memory_order_release);
    prof_.mainStackLimit.store(stackLimit, std::memory_order_release);
    prof_.mainSlot.store(s1, std::memory_order_release);
    if (!prof_.l2Ready.load(std::memory_order_acquire)) ProfValidateLevel2(mhMain);
    if (prof_.censusNeeded.exchange(false, std::memory_order_acq_rel)) {
        prof::MoveLineCensusSnapshot snap{};
        if (ProfCaptureMoveLineCensusSEH(exeBase_, exeEnd_, snap)) {
            std::lock_guard<std::mutex> lk(prof_.mx);
            prof_.census = snap;
        }
    }

    if (prof_.marks.h0Enter != 0ULL) {
        std::uint64_t ph[prof::kExactPhaseCount]{};
        const std::uint32_t missing = prof::ComputeExactPhases(prof_.marks, now, ph);
        prof::FrameExtras& ex = prof_.extras;
        ex.dispatchRenderTicks = prof_.renderDispTicks.exchange(0ULL, std::memory_order_acq_rel);
        ex.dispatchRenderCalls = static_cast<std::uint32_t>(prof_.renderDispCalls.exchange(0ULL, std::memory_order_acq_rel));
        ex.activeSim = inActiveSimTick_.load(std::memory_order_acquire);
        ex.turbo     = turboActive_.load(std::memory_order_acquire);
        ex.renderInfoValid = ProfReadRenderInfoSEH(exeBase_, exeEnd_, ex.renderBusyAtStart, ex.gameRenderWaitMs);
        if (ex.activeSim) (void)ProfReadMoveLinesSEH(exeBase_, exeEnd_, ex);
        if (!prof_.skipNextFrame.exchange(false, std::memory_order_acq_rel)) {
            std::lock_guard<std::mutex> lk(prof_.mx);
            prof_.frames.AddFrame(ph, missing, ex, now);
        }
    } else {
        prof_.skipNextFrame.store(false, std::memory_order_release);
        (void)prof_.renderDispTicks.exchange(0ULL, std::memory_order_acq_rel);
        (void)prof_.renderDispCalls.exchange(0ULL, std::memory_order_acq_rel);
    }
    prof_.marks         = prof::FrameMarks{};
    prof_.extras        = prof::FrameExtras{};
    prof_.contactsDepth = 0U;
    prof_.marks.h0Enter = now;
}

void TasEngine::ProfSampleOnce() noexcept {
    const std::uint64_t now = ProfNow();
    // Acquire `prof_.mainSlot` first so we observe stack bounds published before or at it.
    const std::uintptr_t s1         = prof_.mainSlot.load(std::memory_order_acquire);
    const std::uintptr_t stackLimit = prof_.mainStackLimit.load(std::memory_order_acquire);
    const std::uintptr_t stackBase  = prof_.mainStackBase.load(std::memory_order_acquire);
    const bool rtBusy = prof_.renderThreadActive.load(std::memory_order_relaxed);

    std::size_t   bin      = prof::SampleAggregator::kBinNoSlot;
    int           l2       = -1;
    bool          haveRa2  = false;
    std::uint32_t ra2Rva   = 0U;
    bool          haveLine = false;
    std::int64_t  lineIdx  = -1;
    bool          haveUnk  = false;
    std::uint32_t unkRva   = 0U;

    std::uint64_t ra = 0ULL;
    if (s1 != 0U &&
        prof::IsAddrInStackBounds(s1, sizeof(std::uint64_t), stackLimit, stackBase) &&
        ProfReadU64SEH(s1, ra)) {
        if (ra < exeBase_ || ra >= exeEnd_) {
            bin = prof::SampleAggregator::kBinOutsideExe;
        } else {
            const std::uint32_t rva = static_cast<std::uint32_t>(ra - exeBase_);
            const int site = prof::FindStSite(rva);
            if (site < 0) {
                bin     = prof::SampleAggregator::kBinUnknownRa;
                haveUnk = true;
                unkRva  = rva;
            } else {
                bin = static_cast<std::size_t>(site);
                if (prof_.l2Ready.load(std::memory_order_acquire)) {
                    l2 = prof_.siteL2[site];
                    if (l2 >= 0 && prof_.l2Ok[l2]) {
                        const std::uintptr_t l2Base = prof_.l2Hooked[l2]
                            ? prof_.hookedL2Slot[l2].load(std::memory_order_acquire)
                            : s1;
                        std::uintptr_t s2 = 0U;
                        std::uint64_t  v2 = 0ULL;
                        if (l2Base != 0U &&
                            prof::SafeSubInStackBounds(l2Base, prof::Level2SlotDelta(prof::kLevel2Specs[l2]),
                                                       sizeof(std::uint64_t), stackLimit, stackBase, s2) &&
                            ProfReadU64SEH(s2, v2)) {
                            haveRa2 = true;
                            ra2Rva  = (v2 >= exeBase_ && v2 < exeEnd_) ? static_cast<std::uint32_t>(v2 - exeBase_) : 0U;
                            if (prof_.lineL3Ok && ra2Rva == prof::kRvaUnitMovePerLineRa &&
                                prof::kLevel2Specs[l2].siteRaRva == 0x01AF3B92U) {
                                const std::uint32_t activeLine = prof_.activeMoveLine.load(std::memory_order_relaxed);
                                if (activeLine < prof::kMoveLineMax) {
                                    haveLine = true;
                                    lineIdx  = static_cast<std::int64_t>(activeLine);
                                } else {
                                    std::uintptr_t lineSlot = 0U;
                                    std::uint64_t  li       = 0ULL;
                                    if (prof::SafeSubInStackBounds(s2, prof::kMoveLineIdxBelowS2,
                                                                   sizeof(std::uint64_t), stackLimit, stackBase, lineSlot) &&
                                        ProfReadU64SEH(lineSlot, li)) {
                                        haveLine = true;
                                        lineIdx  = static_cast<std::int64_t>(static_cast<std::int32_t>(li & 0xFFFFFFFFULL));
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    std::lock_guard<std::mutex> lk(prof_.mx);
    prof_.samples.AddSample(bin, rtBusy);
    if (haveRa2 && l2 >= 0) prof_.samples.AddLevel2(static_cast<std::size_t>(l2), ra2Rva);
    if (haveLine) prof_.samples.AddLine(lineIdx);
    if (haveUnk) prof_.samples.AddUnknownRa(unkRva);
    prof_.samplerLastQpc.store(now, std::memory_order_relaxed);
}

unsigned long __stdcall TasEngine::ProfSamplerThreadProc(void* param) {
    auto* self = static_cast<TasEngine*>(param);
    if (!self) return 0UL;
    // High-resolution waitable timer (Win10 1803+, kernel32); fallback to a classic timer.
    constexpr DWORD kCreateWaitableTimerHighRes = 0x00000002UL;
    HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, kCreateWaitableTimerHighRes, TIMER_ALL_ACCESS);
    if (!timer) timer = ::CreateWaitableTimerW(nullptr, FALSE, nullptr);
    HANDLE stopEv = static_cast<HANDLE>(self->prof_.stopEvent);
    while (!self->prof_.stopReq.load(std::memory_order_acquire)) {
        const std::uint32_t us = self->prof_.periodUs.load(std::memory_order_relaxed);
        if (timer) {
            LARGE_INTEGER due{};
            due.QuadPart = -static_cast<LONGLONG>(us) * 10LL;
            if (::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                if (stopEv) {
                    HANDLE waits[2] = { stopEv, timer };
                    const DWORD r = ::WaitForMultipleObjects(2U, waits, FALSE, 100UL);
                    if (r == WAIT_OBJECT_0) break;
                } else {
                    (void)::WaitForSingleObject(timer, 100UL);
                }
            } else if (stopEv) {
                if (::WaitForSingleObject(stopEv, 1UL) == WAIT_OBJECT_0) break;
            } else {
                ::Sleep(1);
            }
        } else if (stopEv) {
            if (::WaitForSingleObject(stopEv, 1UL) == WAIT_OBJECT_0) break;
        } else {
            ::Sleep(1);
        }
        if (self->prof_.stopReq.load(std::memory_order_acquire)) break;
        self->ProfSampleOnce();
    }
    if (timer) ::CloseHandle(timer);
    return 0UL;
}

// Caller MUST hold `prof_.lifecycleMx`.
void TasEngine::ProfStopSamplerThreadLocked(std::uint32_t waitMs, bool pinOnTimeout) noexcept {
    HANDLE h  = static_cast<HANDLE>(prof_.thread);
    HANDLE ev = static_cast<HANDLE>(prof_.stopEvent);
    prof_.thread = nullptr;
    prof_.stopReq.store(true, std::memory_order_release);
    if (ev) ::SetEvent(ev);
    bool joinedCleanly = true;
    if (h) {
        const DWORD w = ::WaitForSingleObject(h, waitMs);
        joinedCleanly = (w == WAIT_OBJECT_0);
        if (!joinedCleanly) {
            if (pinOnTimeout) {
                HMODULE pinnedMod = nullptr;
                (void)::GetModuleHandleExW(
                    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                    reinterpret_cast<LPCWSTR>(&TasEngine::ProfSamplerThreadProc),
                    &pinnedMod);
            }
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] prof: WARNING sampler thread did not exit within %u ms%s",
                           waitMs, pinOnTimeout ? " (DLL pinned to prevent unmap crash!)" : "");
            }
        }
        ::CloseHandle(h);
    }
    if (joinedCleanly && ev) {
        prof_.stopEvent = nullptr;
        ::CloseHandle(ev);
    }
    // Clear slot before bounds while sampler is joined.
    prof_.mainSlot.store(0U, std::memory_order_release);
    for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
        prof_.hookedL2Slot[i].store(0U, std::memory_order_release);
    }
    prof_.mainStackLimit.store(0U, std::memory_order_release);
    prof_.mainStackBase.store(0U, std::memory_order_release);
    prof_.renderThreadActive.store(false, std::memory_order_release);
}

#if TAS_UNIT_TESTS_ENABLED
void TasEngine::ProfSetEnabledForTest(bool en) noexcept {
    prof_.mainTid.store(static_cast<std::uint32_t>(::GetCurrentThreadId()), std::memory_order_release);
    prof_.enabled.store(en, std::memory_order_release);
    if (!en) {
        for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
            prof_.hookedL2Slot[i].store(0U, std::memory_order_release);
        }
    }
}

std::uint32_t TasEngine::GetProfLevel2SampleCountForTest(std::size_t l2Idx, std::uint32_t ra2Rva) const {
    if (l2Idx >= prof::kLevel2SpecCount) return 0U;
    std::lock_guard<std::mutex> lk(prof_.mx);
    const auto& rc = prof_.samples.Level2(l2Idx);
    for (std::uint32_t i = 0U; i < rc.used; ++i) {
        if (rc.e[i].ra == ra2Rva) {
            return static_cast<std::uint32_t>(rc.e[i].n);
        }
    }
    return 0U;
}
#endif

#endif // TAS_DEV_TOOLS

} // namespace tas
