#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Dual-Channel IPC Client
//  - Discovers `MonsterHunterWorld.exe` PID automatically (or attaches by PID)
//  - Lock-free read-only Seqlock SHM polling (`Local\MHW_TAS_SHM_<pid>`)
//  - Overlapped length-prefixed Named Pipe RPC (`\\.\pipe\mhw_tas_ctrl_<pid>`)
//    with bounded timeouts so a stalled game never freezes the Studio GUI
// ============================================================================
#include "tas_ipc_protocol.h"
#include "tas_tape.h"

#include <cstdint>
#include <string>
#include <vector>

namespace studio {

class StudioIpcClient {
public:
    StudioIpcClient() noexcept = default;
    ~StudioIpcClient() noexcept { Disconnect(); }

    StudioIpcClient(const StudioIpcClient&) = delete;
    StudioIpcClient& operator=(const StudioIpcClient&) = delete;

    // Auto-detects `MonsterHunterWorld.exe` PID (returns 0 if not running).
    static std::uint32_t FindMhwProcessId() noexcept;

    bool Connect(std::uint32_t pid, const char* suffixOrNull = nullptr);
    void Disconnect() noexcept;

    bool IsConnected() const noexcept { return connected_; }
    std::uint32_t ConnectedPid() const noexcept { return pid_; }
    const std::string& LastError() const noexcept { return lastErr_; }
    const tas::TasIpcInfoData& RemoteInfo() const noexcept { return remoteInfo_; }
    std::uint64_t LastRespEditGen() const noexcept { return lastRespEditGen_; }
    std::uint32_t LastRespTotalFrames() const noexcept { return lastRespTotalFrames_; }
    bool AutoRecEnabled() const noexcept { return autoRecEnabled_; }
    bool AutoRecActive() const noexcept { return autoRecActive_; }
    static bool IsAutoRecEnabled(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagAutoRecEnabled) != 0U;
    }
    static bool IsAutoRecActive(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagAutoRecActive) != 0U;
    }
    static bool HasFfMtInfo(const tas::TasShmBody& shm) noexcept {
        return tas::HasShmFfMtInfo(shm.ffMtPacked);
    }
    static bool IsFfMtActive(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagFfMtActive) != 0U;
    }
    static bool IsFfMtAutoLatched(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagFfMtAutoLatched) != 0U;
    }
    static bool IsFfMtTripped(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagFfMtTripped) != 0U;
    }
    static std::uint8_t FfMt1xMode(const tas::TasShmBody& shm) noexcept {
        return tas::UnpackShmFfMt1x(shm.ffMtPacked);
    }
    static std::uint8_t FfMtEffThreads(const tas::TasShmBody& shm) noexcept {
        return tas::UnpackShmFfMtEffThreads(shm.ffMtPacked);
    }
    static bool IsRewindReady(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagRewindReady) != 0U;
    }
    static bool IsRewindCatchup(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagRewindCatchup) != 0U;
    }
    static bool HasRewindLegacyWarn(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagRewindWarnLegacy) != 0U;
    }
    static bool HasRewindGreenzone(const tas::TasShmBody& shm) noexcept {
        return IsRewindReady(shm) &&
               shm.rewind.ringOldestFrame != tas::kTasRewindSlotEmpty &&
               shm.rewind.ringNewestFrame != tas::kTasRewindSlotEmpty &&
               shm.rewind.ringOldestFrame <= shm.rewind.ringNewestFrame;
    }
    static bool IsFrameInGreenzone(const tas::TasShmBody& shm, std::uint32_t frame) noexcept {
        return HasRewindGreenzone(shm) &&
               frame >= shm.rewind.ringOldestFrame &&
               frame <= shm.rewind.ringNewestFrame;
    }
    static bool IsFreeCamEnabled(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagFreeCamEnabled) != 0U;
    }
    static bool IsFreeCamDetached(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagFreeCamDetached) != 0U;
    }
    static bool IsFreeCamPauseOnly(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagFreeCamPauseOnly) != 0U;
    }
    static bool IsFreeCamSimTainted(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagFreeCamSimTainted) != 0U;
    }
    static bool IsFreeCamInvertY(const tas::TasShmBody& shm) noexcept {
        return (shm.flags & tas::kShmFlagFreeCamInvertY) != 0U;
    }

    // Non-blocking lock-free Seqlock SHM read (call every UI frame).
    // Returns true on a fresh consistent snapshot; returns false on transient contention
    // (leaving `IsConnected() == true`) or on server close/crash (calling `Disconnect()`).
    bool PollShm(tas::TasShmBody& outBody) noexcept;

    // Raw binary RPC round-trip over overlapped Named Pipe with bounded timeout.
    bool CallRpc(tas::TasIpcOp op,
                 const void* payload,
                 std::uint32_t payloadSize,
                 tas::TasIpcRespHeader& outResp,
                 std::vector<std::uint8_t>* outData = nullptr);

    // Typed high-level RPC helpers
    bool Ping(std::string* outMsg = nullptr);
    bool GetInfo(tas::TasIpcInfoData& outInfo);
    bool Pause(std::string* outMsg = nullptr);
    bool Resume(std::string* outMsg = nullptr);
    bool Stop(std::string* outMsg = nullptr);
    bool AbortRecord(std::string* outMsg = nullptr);
    bool RebaselineFp(std::string* outMsg = nullptr);
    bool StepFrames(std::uint32_t count, std::string* outMsg = nullptr);
    bool StartRecord(const char* tapeName, bool viaRestart, std::uint32_t questId,
                     std::string* outMsg = nullptr, std::int32_t biqSetId = tas::kBiqSetAuto);
    bool StartPlay(const char* tapeName, bool viaRestart, std::uint32_t questId,
                   std::string* outMsg = nullptr, std::int32_t biqSetId = tas::kBiqSetAuto);
    bool SetFastForward(bool enable, bool hasTarget, std::uint32_t targetFrame, const char* markerOrNull, std::string* outMsg = nullptr);
    bool SetFfMode(std::uint8_t mode, std::uint16_t previewMs, std::string* outMsg = nullptr);
    bool SetAutoRec(bool enabled, std::string* outMsg = nullptr);
    bool SetFfMt1x(std::uint8_t mode1x, std::string* outMsg = nullptr);
    bool SetPlayEndMode(std::uint8_t mode, std::string* outMsg = nullptr);
    bool RenameTape(const char* oldName, const char* newName, std::string* outMsg = nullptr);
    bool SetSlowMo(std::uint32_t factor, std::string* outMsg = nullptr);
    bool RequestRestart(std::uint32_t questId, std::uint8_t postAction,
                        std::string* outMsg = nullptr, std::int32_t biqSetId = tas::kBiqSetAuto);
    bool RerunTo(std::uint32_t targetFrame, bool useTurbo, std::uint32_t questId,
                 std::string* outMsg = nullptr, std::int32_t biqSetId = tas::kBiqSetAuto);
    bool StepUntil(const tas::TasCondStepSpec& spec, std::string* outMsg = nullptr);
    bool CancelStepUntil(std::string* outMsg = nullptr);
    bool TakeOverRecord(bool startPaused, std::uint32_t slowFactor, std::string* outMsg = nullptr);
    bool SetTargetFps(float targetFps, std::string* outMsg = nullptr);
    bool SetLatch(const tas::TasShmLatchPod& pod, std::string* outMsg = nullptr);
    bool ClearLatch(std::string* outMsg = nullptr);
    bool SaveTape(const char* tapeName, std::string* outMsg = nullptr);
    bool LoadTape(const char* tapeName, std::string* outMsg = nullptr);
    bool GetTapeMeta(tas::TasTapeMeta& outMeta);
    bool GetFramesRange(std::uint32_t startFrame, std::uint32_t count, std::vector<tas::TasFrame>& outFrames);
    bool SetFramesRange(std::uint32_t startFrame, const tas::TasFrame* frames, std::uint32_t count, std::string* outMsg = nullptr);
    bool InsertFrames(std::uint32_t atFrame, std::uint32_t count, const tas::TasFrame* framesOrNull, std::string* outMsg = nullptr);
    bool DeleteFrames(std::uint32_t atFrame, std::uint32_t count, std::string* outMsg = nullptr);
    bool TruncateFrames(std::uint32_t newCount, std::string* outMsg = nullptr);
    bool GetMarkers(std::vector<tas::TasTapeMarker>& outMarkers);
    bool SetMarker(std::uint32_t frame, const char* name, std::string* outMsg = nullptr);
    bool DeleteMarker(const char* name, std::string* outMsg = nullptr);
    bool SetSweetspot(const char* spec, std::string* outMsg = nullptr);
    bool ExecMiraCmd(const char* cmdLine, std::string* outMsg = nullptr);
    bool GetBetterInqSets(std::vector<tas::TasIpcBiqSetEntry>& outSets);
    bool SetTapeBiqMeta(const tas::TasIpcSetTapeBiqReq& req, std::string* outMsg = nullptr);
    bool ApplyTapeRng(const char* tapeNameOrNull = nullptr, std::string* outMsg = nullptr);
    bool StampTapeEquip(const char* tapeNameOrNull = nullptr, std::string* outMsg = nullptr);
    bool StampEquipFromBiq(std::int32_t setIdOrAuto,
                           const char* tapeNameOrNull = nullptr,
                           std::string* outMsg = nullptr);
    bool SetEquipConfig(int applyEquip, int applyLayered, int applyItems, int embedOnRecord,
                        bool clearTapeEquip = false, std::string* outMsg = nullptr);
    bool RewindTo(std::uint32_t targetFrame,
                  bool spliceAfter,
                  bool allowRerunFallback = true,
                  std::string* outMsg = nullptr);
    bool SaveStateSlot(std::uint32_t slot,
                       const char* labelOrNull = nullptr,
                       std::string* outMsg = nullptr);
    bool LoadStateSlot(std::uint32_t slot, std::string* outMsg = nullptr);
    bool RewindClear(std::string* outMsg = nullptr);
    bool RewindSetConfig(std::uint32_t budgetMb,
                         std::uint16_t intervalF,
                         std::uint8_t enabled,
                         std::uint8_t diagScan,
                         std::string* outMsg = nullptr);
    bool SetFreeCam(int enableOpt,
                    int pauseOnlyOpt = -1,
                    int invertYOpt = -1,
                    bool resetNow = false,
                    float mouseSens = 0.0f,
                    float stickSens = 0.0f,
                    float zoomStep = 0.0f,
                    std::string* outMsg = nullptr);

private:
    bool EnsurePipeOpen();
    bool CheckPipeAlive() noexcept;
    bool WriteExact(const void* src, std::size_t bytes, std::uint32_t timeoutMs = 4000U) noexcept;
    bool ReadExact(void* dst, std::size_t bytes, std::uint32_t timeoutMs = 6000U) noexcept;

    bool                connected_           = false;
    bool                autoRecEnabled_      = false;
    bool                autoRecActive_       = false;
    std::uint32_t       pid_                 = 0U;
    std::uint32_t       nextReqId_           = 1U;
    std::uint64_t       lastRespEditGen_     = 0ULL;
    std::uint32_t       lastRespTotalFrames_ = 0U;
    std::uint64_t       lastPipeProbeMs_     = 0ULL;
    std::string         shmName_;
    std::string         pipeName_;
    std::string         lastErr_;
    tas::TasIpcInfoData remoteInfo_{};

    void*                     shmHandle_  = nullptr;
    const tas::TasShmLayout*  shmView_    = nullptr;
    void*                     pipeHandle_ = nullptr;
    void*                     ioEvent_    = nullptr;
};

} // namespace studio
