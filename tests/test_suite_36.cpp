// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 36
// ============================================================================
#include "test_t52_helpers.h"

bool Test56_CheckProfAndTripwire(tas::TasEngine& eng,
                                  std::uintptr_t exeBase,
                                  const std::string& tasDir,
                                  const std::string& iniPath,
                                  std::uintptr_t unit15_0,
                                  std::uintptr_t unit15_27,
                                  std::uintptr_t fakeMainPtr,
                                  std::uint32_t obsUnregBase56) {
    const auto callMoveLine = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uint32_t)>(exeBase + tas::addr::kRvaUnitMoveLine);
        // (g) 1-shot `$rng tas prof classes 15`: runs ALL 28 units serially in exact order, writes prof_classes_last.txt, auto-disarms!
        {
            std::string clsMsg;
            EXPECT(eng.ProfCaptureLineClasses(15U, &clsMsg), "Test 56(2): ProfCaptureLineClasses(15) failed");
            g_t56.serialOrderUnits.clear();
            const std::uint32_t execBeforeCls = g_t56.execJobCalls;
            callMoveLine(g_t56.fakeUnit, 15U);
            EXPECT(g_t56.execJobCalls == execBeforeCls && g_t56.serialOrderUnits.size() == 28U &&
                   g_t56.serialOrderUnits[0] == unit15_0 && g_t56.serialOrderUnits[27] == unit15_27,
                   "Test 56(2): prof classes must run all 28 units serially in exact linked-list order");
            const std::string clsRep = eng.GetLastClassProfileReportForTest();
            EXPECT(clsRep.find("MoveLine 15 per-class CPU profile (mode=qpc, units=28, classes=5)") != std::string::npos &&
                   clsRep.find("uGimmickModel") != std::string::npos &&
                   clsRep.find("uGimmickSpeedTree") != std::string::npos &&
                   clsRep.find("uIvyRope") != std::string::npos &&
                   clsRep.find("uBindBaseModelInstance") != std::string::npos &&
                   clsRep.find("uHumanClaw") != std::string::npos,
                   "Test 56(2): prof classes report missing expected classes:\n%s", clsRep.c_str());
            ::DeleteFileA((tasDir + "\\prof_classes_last.txt").c_str());
        }

        // (h) SEH __finally unwind inside Line 10 executeJob MUST restore sMain+0xCC=1 & clear MoveL10 scope bit!
        g_t56.throwInExecJob = true;
        bool caught56 = false;
        try { callMoveLine(g_t56.fakeUnit, 10U); } catch (int c) { caught56 = (c == 0x5656); }
        g_t56.throwInExecJob = false;
        EXPECT(caught56 &&
               *reinterpret_cast<const std::uint32_t*>(reinterpret_cast<std::uint8_t*>(fakeMainPtr) + tas::addr::kOffMainThreadNum) == 1U &&
               eng.GetFfMtActiveScopeMaskForTest() == 0U,
               "Test 56(2): Line 10 SEH __finally failed to restore +0xCC=1 and clear MoveL10 scope");

        // (i) Foreign-thread RNG inside Line 10 executeJob MUST trip tripwire with scope=0x100(MoveL10)!
        g_t56.runTripTest       = true;
        g_t56.expectedTripScope = tas::FfMtScopeBit(tas::kFfMtScopeMoveLine10);
        g_t56.tripOk            = false;
        callMoveLine(g_t56.fakeUnit, 10U);
        g_t56.runTripTest       = false;
        EXPECT(g_t56.tripOk, "Test 56(2): foreign-thread RNG inside MoveL10 must trip with scope=0x100(MoveL10)");

        // Subsequent Line 15 & Line 10 calls immediately fall back to serial orig after tripwire!
        const std::uint32_t origAfterTrip = g_t56.origMoveLineCalls;
        callMoveLine(g_t56.fakeUnit, 15U);
        callMoveLine(g_t56.fakeUnit, 10U);
        EXPECT(g_t56.origMoveLineCalls == origAfterTrip + 2U,
               "Test 56(2): Line 15 & Line 10 must fall back to serial immediately after tripwire");

        // (j) Verify prof_last.txt emits MoveL15=, MoveL10=, l15Split, l10Split, netMove=3, [B2], rejectedComp(+88), scope=0x100(MoveL10)
        {
            std::string dumpPath, dumpBrief;
            EXPECT(eng.ProfDump(&dumpPath, &dumpBrief), "Test 56(2): ProfDump failed");
            std::FILE* pf = nullptr;
            EXPECT(::fopen_s(&pf, dumpPath.c_str(), "rb") == 0 && pf != nullptr, "Test 56(2): open prof_last.txt");
            std::string profTxt;
            if (pf) {
                char tmp[1024];
                std::size_t nr = 0U;
                while ((nr = std::fread(tmp, 1U, sizeof(tmp), pf)) > 0U) profTxt.append(tmp, nr);
                std::fclose(pf);
            }
            EXPECT(profTxt.find(",MoveL15=") != std::string::npos &&
                   profTxt.find(",MoveL10=") != std::string::npos &&
                   profTxt.find("l15Split[mt=19,ser=9] l10Split[mt=38,ser=10]") != std::string::npos &&
                   profTxt.find("skipHits[shadowCull=0,drawModel=0,netMove=3,matCb=0,effDraw=0,instDraw=0]") != std::string::npos &&
                   profTxt.find("[B2] MOVE-AFTER (v50) LINES") != std::string::npos &&
                   profTxt.find("uGimmickModel fields (n=18):") != std::string::npos &&
                   profTxt.find("pureMtEligible=19/28") != std::string::npos &&
                   profTxt.find("split-pass MT audit: pureMtEligible=19/24") != std::string::npos &&
                   profTxt.find("rejectedComp(+88):") != std::string::npos &&
                   profTxt.find("cpUnknownTest") != std::string::npos &&
                   profTxt.find("cpObjCollision[dirty]") != std::string::npos &&
                   profTxt.find("scope=0x80(MoveL10)") != std::string::npos,
                   "Test 56(2): prof_last.txt missing Pass 2b/2d fields!\n%s", profTxt.c_str());
            ::DeleteFileA(dumpPath.c_str());
        }

        eng.SetUnitMoveLineTargetsForTest(nullptr, nullptr);
        eng.Shutdown();
        EXPECT(g_t52.obsUnregCount == obsUnregBase56 + 1U &&
               g_t52.obsUnregCount == g_t52.obsRegCount &&
               !eng.IsFfMtObserverRegistered() && g_t52.regObsFn == nullptr,
               "Test 56(2): Shutdown must cleanly disarm GlobalObserver");
        ::DeleteFileA(iniPath.c_str());
        ::DeleteFileA((tasDir + "\\t56_tape.mtas").c_str());
        ::DeleteFileA((tasDir + "\\t56_tape.fp.bin").c_str());
    return true;
}
