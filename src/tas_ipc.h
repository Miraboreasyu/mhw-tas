#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS — Dual-Channel IPC Server (SHM + Named Pipe)
//  - Pure `KERNEL32.dll` implementation (zero extra runtime DLL imports)
//  - Seqlock 64 KB Shared Memory publisher (`PublishShm`)
//  - Non-blocking overlapped Named Pipe listener thread that marshals every
//    RPC onto the game's main thread (`PumpMainThreadRpc`) with clean shutdown
// ============================================================================
#include "tas_ipc_protocol.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace tas {

struct TasIpcRpcInvocation {
    TasIpcOp                   op    = TasIpcOp::Invalid;
    std::uint32_t              reqId = 0U;
    std::vector<std::uint8_t>  reqPayload;
    TasIpcRespHeader           respHeader{};
    std::vector<std::uint8_t>  respData;
};

using TasIpcDispatchFn    = void(*)(TasIpcRpcInvocation& inv, void* userCtx) noexcept;
using TasIpcTimeoutDiagFn = void(*)(TasIpcOp op, std::uint32_t timeoutMs, void* userCtx) noexcept;

class TasIpcServer {
public:
    TasIpcServer() noexcept = default;
    ~TasIpcServer() noexcept { Stop(); }

    TasIpcServer(const TasIpcServer&) = delete;
    TasIpcServer& operator=(const TasIpcServer&) = delete;

    // Starts SHM (`Local\MHW_TAS_SHM_<pid>[_<suffix>]`) and Named Pipe server
    // (`\\.\pipe\mhw_tas_ctrl_<pid>[_<suffix>]`). Optional `suffixOrNull` is for
    // isolated offline unit tests.
    bool Start(std::uint32_t pid,
               TasIpcDispatchFn dispatchFn,
               void* userCtx,
               const char* suffixOrNull = nullptr) noexcept;

    // Phase 1 of shutdown: non-blocking signal to wake pipe thread and abort queued RPCs.
    // Safe to call BEFORE draining hooks/watchdogs.
    void SignalStop() noexcept;

    // Phase 2 of shutdown: join pipe thread, mark SHM closed, unmap view & close handles.
    // Call ONLY AFTER all main-thread hooks/watchdogs that invoke PublishShm/PumpMainThreadRpc have drained.
    void JoinAndCleanup(bool skipViewUnmap = false) noexcept;

    // Convenience two-phase stop (`SignalStop()` + `JoinAndCleanup()`).
    void Stop() noexcept;

    bool IsRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    const std::string& ShmName() const noexcept { return shmName_; }
    const std::string& PipeName() const noexcept { return pipeName_; }
    void SetTimeoutDiagCallback(TasIpcTimeoutDiagFn fn, void* ctx) noexcept {
        timeoutDiagFn_  = fn;
        timeoutDiagCtx_ = ctx;
    }

    // Lock-free Seqlock write of 64 KB telemetry snapshot (`< 1 us` on main thread).
    void PublishShm(const TasShmBody& body) noexcept;

    // Drains all pending pipe RPCs on the calling (main) thread, invoking `dispatchFn`
    // and signaling the pipe worker thread to transmit each response.
    std::uint32_t PumpMainThreadRpc() noexcept;

    // Read-only helper to verify Seqlock reads (used by both offline tests & Studio).
    static bool ReadShmSeqlock(const TasShmLayout* shm,
                               TasShmBody& outBody,
                               std::uint32_t maxRetries = 32U) noexcept;

private:
    struct PendingRpc {
        TasIpcRpcInvocation inv;
        void*               doneEvent = nullptr; // Win32 HANDLE (closed in destructor)
        std::atomic<bool>   aborted{ false };

        PendingRpc() noexcept = default;
        ~PendingRpc() noexcept;
        PendingRpc(const PendingRpc&) = delete;
        PendingRpc& operator=(const PendingRpc&) = delete;
    };

    static unsigned long __stdcall PipeThreadEntry(void* param) noexcept;
    void PipeThreadLoop() noexcept;
    bool ServeSingleClient(void* hPipe) noexcept;
    bool ReadExactOverlapped(void* hPipe, void* dst, std::size_t bytes) noexcept;
    bool WriteExactOverlapped(void* hPipe, const void* src, std::size_t bytes) noexcept;
    bool SubmitRpcToMainThread(TasIpcRpcInvocation& inv, std::uint32_t timeoutMs) noexcept;

    std::atomic<bool> running_{ false };
    std::atomic<bool> stopRequested_{ false };
    bool              poisoned_ = false;

    std::string       shmName_;
    std::string       pipeName_;
    TasIpcDispatchFn    dispatchFn_     = nullptr;
    void*               userCtx_        = nullptr;
    TasIpcTimeoutDiagFn timeoutDiagFn_  = nullptr;
    void*               timeoutDiagCtx_ = nullptr;

    void*             shmHandle_   = nullptr; // HANDLE
    TasShmLayout*     shmView_     = nullptr;
    void*             stopEvent_   = nullptr; // Manual-reset Win32 HANDLE
    void*             pipeThread_  = nullptr; // Win32 thread HANDLE
    std::uint64_t     localShmSeq_ = 0ULL;

    std::mutex                                  rpcMx_;
    std::deque<std::shared_ptr<PendingRpc>>     rpcQueue_;
};

} // namespace tas
