// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Verification Suite Entrypoint
// ============================================================================
#include "test_common.h"

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("=== MHW:I 15.23 rng_tas Offline Verification Suite ===\n");
    bool ok = true;
    auto runSuite = [&](bool (*fn)()) {
        if (!fn()) {
            ok = false;
            tas::TasEngine::Instance().Shutdown();
        }
    };
    runSuite(&Test_HookProloguesAgainstTextBin);
    runSuite(&Test_PagedFrameBuffer);
    runSuite(&Test_MtasV1RoundTrip);
    runSuite(&Test_FingerprintsAndCauses);
    runSuite(&Test_AtomicDetourAndQuiescence);
    runSuite(&Test_E9ChainingAndRestore);
    runSuite(&Test_BetterInqClientOffline);
    runSuite(&Test_TasEngineAutoSaveAndRngMode);
    runSuite(&Test_RecordRestartVerify10AndWatchdogRechain);
    runSuite(&Test_Phase0Fixes_CritShortcutVerifyAndDesync);
    runSuite(&Test_TrueSingleThreadLockAndPadRumble);
    runSuite(&Test_BetterInqSetIdOverrideAndAsyncRetries);
    runSuite(&Test_EmoteCamDiagAndVerifyGameplaySummary);
    runSuite(&Test_Frame0CameraSpringAndWallProbeReset);
    runSuite(&Test_FastForwardRestartAndVerifyFfModes);
    runSuite(&Test_AutoSkipCgAndUnattendedAutoVerify);
    runSuite(&Test_InputIsolationAndPreFrame0Blocking);
    runSuite(&Test_CodeReviewHardening);
    runSuite(&Test_SyncNativeLoadingAndColdHubParity);
    runSuite(&Test_OverlayConsoleOpenDuringVerifyAndPause);
    runSuite(&Test_QuestTimerTelemetryHashAndDiff);
    runSuite(&Test_CameraPreOrigPreservationAndF0VelReset);
    runSuite(&Test_VerifyTrial1RefFpCheckAndAutoVerifyGate);
    runSuite(&Test_Frame0CameraLerpProxResetAndDiagFields);
    runSuite(&Test_F7548SweetspotFixes_TurboScopeRngCondAndContactCanon);
    runSuite(&Test_Frame0PurgeLazyWeaponAndPlayerCollNodes);
    runSuite(&Test_MtasRngThkPresetBodyAndSweetspotRoundTrip);
    runSuite(&Test_SweetspotParserAndSelector);
    runSuite(&Test_SweetspotConsumeContactsStackAndCollNodePlReader);
    runSuite(&Test_ThkCritSweetspotCapturePlayRestoreLifecycle);
    runSuite(&Test_ConditionGatedStepping);
    runSuite(&Test_PagedFrameBufferHotEdit);
    runSuite(&Test_IpcShmAndNamedPipeRoundTrip);
    runSuite(&Test_StudioIpcClientFullRoundTrip);
    runSuite(&Test_Phase1CodeReviewRegressions);
    runSuite(&Test_Option1_TakeOverSpliceHeadAimAndHeaderOnly);
    runSuite(&Test_BetterInqLoadoutSwitchingAndCrossUserMtas);
    runSuite(&Test_ExternalBetterInqRestartRestartsRecording);
    runSuite(&Test_EarlyCtrlF0AnchorAndLegacyCompat);
    runSuite(&Test_TapeRngAutoApplyBeforeRecordAndDirectRpc);
    runSuite(&Test_Frame0SkeletonIirResetRestartGuardAndNonMhCamera);
    runSuite(&Test_GranularCancelHitstopFatalisAndMultiFps90);
    runSuite(&Test_AutoBackupAbortRecordAndRebaselineFp);
    runSuite(&Test_TurboTier2RenderSkip_StateMachineHooksIpcAndIni);
    runSuite(&Test_MasterSeedTapeRoundTripPlayF0ApplyAndRestore);
    runSuite(&Test_AutoReseedSuppressionAndPreRestartRecordRoll);
    runSuite(&Test_AutoRecUnifiedAutoSaveAndMultiplayerGuards);
    runSuite(&Test_AutoRecResetOnlyGuardAndWaitingControlQuestMatch);
    runSuite(&Test_AutoRecRewardScreenGuardAndPersistentBlendWalkReset);
    runSuite(&Test_EndedQuestRestartGuardAndHubItemPouchRefill);
    runSuite(&Test_PhaseProfilerAggregationAndBinaryTables);
    runSuite(&Test_DeterministicScopeMtFfAndMoveLineCensus);
    runSuite(&Test_ReplayAuthoritativeTapeQuestId);
    runSuite(&Test_BiqSessionPatchAndUnsavedEditsSplit);
    runSuite(&Test_Phase2A_Arena32NonPreviewSkipsAndInstancingV50Mt);
    runSuite(&Test_Phase2A_Pass2_NetworkThrottle_Line15SplitMt_ExtendedProfiler);
    runSuite(&Test_Pass2c_ParallelContactsNeutralizer_JoinBlock_And_HookedProfL2);
    runSuite(&Test_StageP2B_OptInVfxMoveLines_L19_L34);
    runSuite(&Test_Phase3_Wave1B_QueueDrainAndLine15CompWhitelist);
    runSuite(&Test_Phase3_Wave2_FastBypassAndNonPreviewRenderSkips);
    runSuite(&Test_WwiseQueue1BackpressureAndSafetyFixes);
    runSuite(&Test_Frame0AnimSlotOverFrameResetAndAnimDiag);
    runSuite(&Test_V100ReleaseHardeningRegressions);
    runSuite(&Test_1xScopedMtAutoAndSessionLifecycle);
    runSuite(&Test_RewindEngineCodecRingDiagIpcAndHooks);
    runSuite(&Test_OverlayUiIntegrationAndCommandDispatch);
    runSuite(&Test_ManualCgSkipWhenAutoSkipOff);
    runSuite(&Test_TasCaptureService);
    runSuite(&Test_HubWarmupQuickResetEnemyCleanupAndUlpTolerance);
    runSuite(&Test_EmbeddedBase64EquipAndItemsRoundTrip);
    runSuite(&Test_FreeCamOrbitIsolationAndUi);

    (void)RemoveDirectoryRecursiveA("build\\test_tas_engine_tmp");
    if (!ok || g_failed > 0) {
        std::printf("=== FAILED (%d failures) ===\n", g_failed);
        return 1;
    }
    std::printf("=== ALL 71 OFFLINE TEST SUITES PASSED ===\n");
    return 0;
}
