// ============================================================================
//  MHW:I 15.23 Standalone TAS — Dual-Channel IPC Server Implementation
//  Strictly `KERNEL32.dll` only (CreateFileMappingA / CreateNamedPipeA /
//  Overlapped ReadFile / WriteFile / CreateEventW / CreateThread).
// ============================================================================
#include "tas_ipc.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>
#include <cstring>

namespace tas {

namespace {

inline void CloseHandleSafe(void*& h) noexcept {
    if (h != nullptr && h != INVALID_HANDLE_VALUE) {
        ::CloseHandle(static_cast<HANDLE>(h));
    }
    h = nullptr;
}

void PinCurrentModuleForSafety() noexcept {
    HMODULE hSelf = nullptr;
    (void)::GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&PinCurrentModuleForSafety),
        &hSelf);
}

} // namespace

TasIpcServer::PendingRpc::~PendingRpc() noexcept {
    CloseHandleSafe(doneEvent);
}

bool TasIpcServer::Start(std::uint32_t pid,
                         TasIpcDispatchFn dispatchFn,
                         void* userCtx,
                         const char* suffixOrNull) noexcept {
    if (running_.load(std::memory_order_acquire)) return true;
    if (poisoned_ || !dispatchFn) return false;

    try {
        dispatchFn_ = dispatchFn;
        userCtx_    = userCtx;
        stopRequested_.store(false, std::memory_order_release);

        char shmBuf[128]{};
        char pipeBuf[128]{};
        if (suffixOrNull && suffixOrNull[0] != '\0') {
            std::snprintf(shmBuf,  sizeof(shmBuf),  "Local\\MHW_TAS_SHM_%u_%s",  pid, suffixOrNull);
            std::snprintf(pipeBuf, sizeof(pipeBuf), "\\\\.\\pipe\\mhw_tas_ctrl_%u_%s", pid, suffixOrNull);
        } else {
            std::snprintf(shmBuf,  sizeof(shmBuf),  "Local\\MHW_TAS_SHM_%u",  pid);
            std::snprintf(pipeBuf, sizeof(pipeBuf), "\\\\.\\pipe\\mhw_tas_ctrl_%u", pid);
        }
        shmName_  = shmBuf;
        pipeName_ = pipeBuf;
    } catch (...) {
        return false;
    }

    // 1. Create 64 KB Seqlock Shared Memory
    HANDLE hMap = ::CreateFileMappingA(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        0U,
        static_cast<DWORD>(kTasShmSize),
        shmName_.c_str());
    if (!hMap) {
        return false;
    }

    void* view = ::MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0U, 0U, kTasShmSize);
    if (!view) {
        ::CloseHandle(hMap);
        return false;
    }

    std::memset(view, 0, kTasShmSize);
    auto* layout = static_cast<TasShmLayout*>(view);
    layout->seq      = 1ULL;
    std::atomic_thread_fence(std::memory_order_release);
    layout->magic    = kTasShmMagic;
    layout->version  = kTasShmVersion;
    layout->bodySize = static_cast<std::uint32_t>(sizeof(TasShmBody));
    ::InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&layout->seq), 2LL);
    localShmSeq_     = 2ULL;

    shmHandle_ = hMap;
    shmView_   = layout;

    // 2. Create manual-reset stop event
    HANDLE hStop = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!hStop) {
        Stop();
        return false;
    }
    stopEvent_ = hStop;

    // 3. Start background overlapped Named Pipe listener thread
    HANDLE hThr = ::CreateThread(nullptr, 0U, &TasIpcServer::PipeThreadEntry, this, 0U, nullptr);
    if (!hThr) {
        running_.store(false, std::memory_order_release);
        Stop();
        return false;
    }
    pipeThread_ = hThr;
    running_.store(true, std::memory_order_release);
    return true;
}

void TasIpcServer::SignalStop() noexcept {
    stopRequested_.store(true, std::memory_order_release);
    if (stopEvent_) {
        ::SetEvent(static_cast<HANDLE>(stopEvent_));
    }

    // Abort any RPC currently waiting in queue so pipe thread unblocks immediately
    std::deque<std::shared_ptr<PendingRpc>> abortedList;
    {
        std::lock_guard<std::mutex> lk(rpcMx_);
        abortedList.swap(rpcQueue_);
    }
    for (auto& p : abortedList) {
        if (p) {
            p->aborted.store(true, std::memory_order_release);
            if (p->doneEvent) {
                ::SetEvent(static_cast<HANDLE>(p->doneEvent));
            }
        }
    }
}

void TasIpcServer::JoinAndCleanup(bool skipViewUnmap) noexcept {
    SignalStop();

    bool pipeExitedCleanly = true;
    if (pipeThread_) {
        HANDLE hThr = static_cast<HANDLE>(pipeThread_);
        if (::WaitForSingleObject(hThr, 2000U) == WAIT_TIMEOUT) {
            if (stopEvent_) ::SetEvent(static_cast<HANDLE>(stopEvent_));
            if (::WaitForSingleObject(hThr, 1000U) == WAIT_TIMEOUT) {
                pipeExitedCleanly = false;
                poisoned_ = true;
                skipViewUnmap = true;
                // Prevent FreeLibrary unmap crash if the background thread could not join in time
                PinCurrentModuleForSafety();
            }
        }
        ::CloseHandle(hThr);
        pipeThread_ = nullptr;
    }

    running_.store(false, std::memory_order_release);

    if (shmView_) {
        // Mark magic 0 cleanly on unload so external Studio sees disconnect immediately
        auto* seqAtom = reinterpret_cast<volatile LONG64*>(&shmView_->seq);
        ::InterlockedExchange64(seqAtom, static_cast<LONG64>(localShmSeq_ + 1ULL));
        shmView_->magic = 0U;
        ::InterlockedExchange64(seqAtom, static_cast<LONG64>(localShmSeq_ + 2ULL));
        localShmSeq_ += 2ULL;
        if (!skipViewUnmap) {
            ::UnmapViewOfFile(shmView_);
            shmView_ = nullptr;
        }
    }
    if (!skipViewUnmap) {
        CloseHandleSafe(shmHandle_);
    }
    if (pipeExitedCleanly) {
        CloseHandleSafe(stopEvent_);
        dispatchFn_ = nullptr;
        userCtx_    = nullptr;
    }
}

void TasIpcServer::Stop() noexcept {
    SignalStop();
    JoinAndCleanup();
}

void TasIpcServer::PublishShm(const TasShmBody& body) noexcept {
    TasShmLayout* layout = shmView_;
    if (!layout || stopRequested_.load(std::memory_order_acquire)) return;

    auto* seqAtom = reinterpret_cast<volatile LONG64*>(&layout->seq);
    if (!running_.load(std::memory_order_acquire)) {
        if (layout->magic != 0U) {
            const std::uint64_t oddSeq  = localShmSeq_ + 1ULL;
            const std::uint64_t evenSeq = localShmSeq_ + 2ULL;
            ::InterlockedExchange64(seqAtom, static_cast<LONG64>(oddSeq));
            layout->magic = 0U;
            ::InterlockedExchange64(seqAtom, static_cast<LONG64>(evenSeq));
            localShmSeq_ = evenSeq;
        }
        return;
    }
    const std::uint64_t oddSeq  = localShmSeq_ + 1ULL;
    const std::uint64_t evenSeq = localShmSeq_ + 2ULL;

    ::InterlockedExchange64(seqAtom, static_cast<LONG64>(oddSeq));
    std::memcpy(&layout->body, &body, sizeof(TasShmBody));
    ::InterlockedExchange64(seqAtom, static_cast<LONG64>(evenSeq));
    localShmSeq_ = evenSeq;
}

bool TasIpcServer::ReadShmSeqlock(const TasShmLayout* shm,
                                  TasShmBody& outBody,
                                  std::uint32_t maxRetries) noexcept {
    if (!shm) return false;
    // Aligned 64-bit loads are natively atomic on x64 and strictly read-only (safe on FILE_MAP_READ views;
    // NEVER use InterlockedCompareExchange64 on a read-only mapping because LOCK CMPXCHG writes!).
    const auto* seqPtr = reinterpret_cast<const volatile std::uint64_t*>(&shm->seq);
    const std::uint32_t tries = (maxRetries == 0U) ? 1U : maxRetries;

    for (std::uint32_t attempt = 0U; attempt < tries; ++attempt) {
        const std::uint64_t s1 = *seqPtr;
        std::atomic_thread_fence(std::memory_order_acquire);
        if ((s1 & 1ULL) != 0ULL) {
            ::SwitchToThread();
            continue;
        }
        if (shm->magic != kTasShmMagic || shm->version != kTasShmVersion ||
            shm->bodySize != sizeof(TasShmBody)) {
            return false;
        }
        std::memcpy(&outBody, &shm->body, sizeof(TasShmBody));
        std::atomic_thread_fence(std::memory_order_acquire);
        const std::uint64_t s2 = *seqPtr;
        if (s1 == s2) {
            return true;
        }
    }
    return false;
}

std::uint32_t TasIpcServer::PumpMainThreadRpc() noexcept {
    if (!running_.load(std::memory_order_acquire) ||
        !dispatchFn_ ||
        stopRequested_.load(std::memory_order_acquire)) {
        return 0U;
    }

    std::uint32_t processed = 0U;
    for (;;) {
        std::shared_ptr<PendingRpc> req;
        {
            std::lock_guard<std::mutex> lk(rpcMx_);
            if (rpcQueue_.empty()) break;
            req = std::move(rpcQueue_.front());
            rpcQueue_.pop_front();
        }
        if (!req) continue;
        if (req->aborted.load(std::memory_order_acquire) ||
            stopRequested_.load(std::memory_order_acquire)) {
            req->aborted.store(true, std::memory_order_release);
            if (req->doneEvent) {
                ::SetEvent(static_cast<HANDLE>(req->doneEvent));
            }
            continue;
        }
        try {
            dispatchFn_(req->inv, userCtx_);
        } catch (...) {
            req->inv.respHeader.status = static_cast<std::int32_t>(TasIpcStatus::InternalError);
            std::snprintf(req->inv.respHeader.message, sizeof(req->inv.respHeader.message),
                          "Unhandled C++ exception in RPC dispatch");
        }
        if (req->doneEvent) {
            ::SetEvent(static_cast<HANDLE>(req->doneEvent));
        }
        ++processed;
        if (processed >= 64U) break; // Bound per-tick latency
    }
    return processed;
}

unsigned long __stdcall TasIpcServer::PipeThreadEntry(void* param) noexcept {
    auto* self = static_cast<TasIpcServer*>(param);
    if (self) self->PipeThreadLoop();
    return 0U;
}

bool TasIpcServer::ReadExactOverlapped(void* hPipeVoid, void* dst, std::size_t bytes) noexcept {
    HANDLE hPipe = static_cast<HANDLE>(hPipeVoid);
    auto* out = static_cast<std::uint8_t*>(dst);
    std::size_t done = 0U;

    HANDLE hIoEv = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!hIoEv) return false;

    bool ok = true;
    while (done < bytes) {
        if (stopRequested_.load(std::memory_order_acquire)) {
            ok = false;
            break;
        }
        ::ResetEvent(hIoEv);
        OVERLAPPED ov{};
        ov.hEvent = hIoEv;
        const DWORD chunk = static_cast<DWORD>((bytes - done > 65536U) ? 65536U : (bytes - done));
        DWORD got = 0U;
        const BOOL r = ::ReadFile(hPipe, out + done, chunk, &got, &ov);
        if (!r) {
            const DWORD err = ::GetLastError();
            if (err != ERROR_IO_PENDING) {
                ok = false;
                break;
            }
            HANDLE waits[2] = { hIoEv, static_cast<HANDLE>(stopEvent_) };
            const DWORD w = ::WaitForMultipleObjects(2U, waits, FALSE, INFINITE);
            if (w != WAIT_OBJECT_0) {
                ::CancelIoEx(hPipe, &ov);
                ::GetOverlappedResult(hPipe, &ov, &got, TRUE);
                ok = false;
                break;
            }
            if (!::GetOverlappedResult(hPipe, &ov, &got, FALSE)) {
                ok = false;
                break;
            }
        }
        if (got == 0U) {
            ok = false;
            break;
        }
        done += got;
    }

    ::CloseHandle(hIoEv);
    return ok;
}

bool TasIpcServer::WriteExactOverlapped(void* hPipeVoid, const void* src, std::size_t bytes) noexcept {
    HANDLE hPipe = static_cast<HANDLE>(hPipeVoid);
    const auto* in = static_cast<const std::uint8_t*>(src);
    std::size_t done = 0U;

    HANDLE hIoEv = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!hIoEv) return false;

    bool ok = true;
    while (done < bytes) {
        if (stopRequested_.load(std::memory_order_acquire)) {
            ok = false;
            break;
        }
        ::ResetEvent(hIoEv);
        OVERLAPPED ov{};
        ov.hEvent = hIoEv;
        const DWORD chunk = static_cast<DWORD>((bytes - done > 65536U) ? 65536U : (bytes - done));
        DWORD sent = 0U;
        const BOOL r = ::WriteFile(hPipe, in + done, chunk, &sent, &ov);
        if (!r) {
            const DWORD err = ::GetLastError();
            if (err != ERROR_IO_PENDING) {
                ok = false;
                break;
            }
            HANDLE waits[2] = { hIoEv, static_cast<HANDLE>(stopEvent_) };
            const DWORD w = ::WaitForMultipleObjects(2U, waits, FALSE, 5000U);
            if (w != WAIT_OBJECT_0) {
                ::CancelIoEx(hPipe, &ov);
                ::GetOverlappedResult(hPipe, &ov, &sent, TRUE);
                ok = false;
                break;
            }
            if (!::GetOverlappedResult(hPipe, &ov, &sent, FALSE)) {
                ok = false;
                break;
            }
        }
        if (sent == 0U) {
            ok = false;
            break;
        }
        done += sent;
    }

    ::CloseHandle(hIoEv);
    return ok;
}

bool TasIpcServer::SubmitRpcToMainThread(TasIpcRpcInvocation& inv, std::uint32_t timeoutMs) noexcept {
    std::shared_ptr<PendingRpc> req;
    try {
        req = std::make_shared<PendingRpc>();
    } catch (...) {
        inv.respHeader.status = static_cast<std::int32_t>(TasIpcStatus::InternalError);
        std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "Out of memory");
        return false;
    }

    HANDLE hDone = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!hDone) {
        inv.respHeader.status = static_cast<std::int32_t>(TasIpcStatus::InternalError);
        std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "CreateEvent failed");
        return false;
    }

    const TasIpcOp      savedOp    = inv.op;
    const std::uint32_t savedReqId = inv.reqId;
    req->inv       = std::move(inv);
    req->doneEvent = hDone;
    req->aborted.store(false, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lk(rpcMx_);
        if (stopRequested_.load(std::memory_order_acquire)) {
            inv = std::move(req->inv);
            inv.respHeader.status = static_cast<std::int32_t>(TasIpcStatus::NotInitialized);
            std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "IPC server shutting down");
            return false;
        }
        try {
            rpcQueue_.push_back(req);
        } catch (...) {
            inv = std::move(req->inv);
            inv.respHeader.status = static_cast<std::int32_t>(TasIpcStatus::InternalError);
            std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "RPC queue allocation failed");
            return false;
        }
    }

    HANDLE waits[2] = { hDone, static_cast<HANDLE>(stopEvent_) };
    const DWORD w = ::WaitForMultipleObjects(2U, waits, FALSE, timeoutMs);
    if (w != WAIT_OBJECT_0) {
        // Unlink if still queued. If already popped by main thread, do NOT touch `req->inv` or close `doneEvent`:
        // the main thread owns its own `shared_ptr<PendingRpc>` and will release it safely upon completion!
        {
            std::lock_guard<std::mutex> lk(rpcMx_);
            for (auto it = rpcQueue_.begin(); it != rpcQueue_.end(); ++it) {
                if (*it == req) {
                    rpcQueue_.erase(it);
                    break;
                }
            }
        }
        if (w == WAIT_TIMEOUT && timeoutDiagFn_) {
            timeoutDiagFn_(savedOp, timeoutMs, timeoutDiagCtx_);
        }
        req->aborted.store(true, std::memory_order_release);
        inv = TasIpcRpcInvocation{};
        inv.op    = savedOp;
        inv.reqId = savedReqId;
        inv.respHeader.status = static_cast<std::int32_t>(
            (w == WAIT_TIMEOUT) ? TasIpcStatus::Timeout : TasIpcStatus::NotInitialized);
        std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message),
                      (w == WAIT_TIMEOUT) ? "Main thread RPC timeout" : "IPC server stopped");
        return false;
    }

    if (req->aborted.load(std::memory_order_acquire)) {
        inv = TasIpcRpcInvocation{};
        inv.op    = savedOp;
        inv.reqId = savedReqId;
        inv.respHeader.status = static_cast<std::int32_t>(TasIpcStatus::NotInitialized);
        std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "IPC server stopped");
        return false;
    }

    inv = std::move(req->inv);
    return true;
}

bool TasIpcServer::ServeSingleClient(void* hPipeVoid) noexcept {
    while (!stopRequested_.load(std::memory_order_acquire)) {
        TasIpcMsgHeader hdr{};
        if (!ReadExactOverlapped(hPipeVoid, &hdr, sizeof(hdr))) {
            return false;
        }
        if (hdr.magic != kTasIpcMagic || hdr.version != kTasIpcVersion ||
            hdr.payloadSize > kTasIpcMaxPayload) {
            return false;
        }

        TasIpcRpcInvocation inv{};
        inv.op    = static_cast<TasIpcOp>(hdr.op);
        inv.reqId = hdr.reqId;
        if (hdr.payloadSize > 0U) {
            try {
                inv.reqPayload.resize(hdr.payloadSize);
            } catch (...) {
                return false;
            }
            if (!ReadExactOverlapped(hPipeVoid, inv.reqPayload.data(), hdr.payloadSize)) {
                return false;
            }
        }

        if (inv.op == TasIpcOp::Ping) {
            inv.respHeader.status = static_cast<std::int32_t>(TasIpcStatus::Ok);
            std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "pong");
        } else {
            (void)SubmitRpcToMainThread(inv, 7500U);
        }

        const std::size_t totalRespBytes = sizeof(TasIpcRespHeader) + inv.respData.size();
        if (totalRespBytes > kTasIpcMaxPayload) {
            inv.respData.clear();
            inv.respHeader.status = static_cast<std::int32_t>(TasIpcStatus::InternalError);
            std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message),
                          "Response payload exceeds max IPC limit");
        }

        inv.respHeader.dataSize = static_cast<std::uint32_t>(inv.respData.size());
        TasIpcMsgHeader replyHdr{};
        replyHdr.magic       = kTasIpcMagic;
        replyHdr.version     = kTasIpcVersion;
        replyHdr.op          = static_cast<std::uint16_t>(TasIpcOp::Response);
        replyHdr.reqId       = inv.reqId;
        replyHdr.payloadSize = static_cast<std::uint32_t>(sizeof(TasIpcRespHeader) + inv.respData.size());

        if (!WriteExactOverlapped(hPipeVoid, &replyHdr, sizeof(replyHdr))) {
            return false;
        }
        if (!WriteExactOverlapped(hPipeVoid, &inv.respHeader, sizeof(TasIpcRespHeader))) {
            return false;
        }
        if (!inv.respData.empty()) {
            if (!WriteExactOverlapped(hPipeVoid, inv.respData.data(), inv.respData.size())) {
                return false;
            }
        }
    }
    return true;
}

void TasIpcServer::PipeThreadLoop() noexcept {
    HANDLE hConnEv = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!hConnEv) return;

    HANDLE hPipe = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 5 && !stopRequested_.load(std::memory_order_acquire); ++attempt) {
        hPipe = ::CreateNamedPipeA(
            pipeName_.c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1U,
            65536U,
            65536U,
            0U,
            nullptr);
        if (hPipe != INVALID_HANDLE_VALUE) break;
        ::Sleep(50U);
    }
    if (hPipe == INVALID_HANDLE_VALUE) {
        ::CloseHandle(hConnEv);
        running_.store(false, std::memory_order_release);
        return;
    }

    while (!stopRequested_.load(std::memory_order_acquire)) {
        ::ResetEvent(hConnEv);
        OVERLAPPED ov{};
        ov.hEvent = hConnEv;
        bool connected = false;
        if (::ConnectNamedPipe(hPipe, &ov)) {
            connected = true;
        } else {
            const DWORD err = ::GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                connected = true;
            } else if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = { hConnEv, static_cast<HANDLE>(stopEvent_) };
                const DWORD w = ::WaitForMultipleObjects(2U, waits, FALSE, INFINITE);
                if (w == WAIT_OBJECT_0) {
                    DWORD dummy = 0U;
                    connected = (::GetOverlappedResult(hPipe, &ov, &dummy, FALSE) != FALSE);
                } else {
                    ::CancelIoEx(hPipe, &ov);
                    DWORD dummy = 0U;
                    ::GetOverlappedResult(hPipe, &ov, &dummy, TRUE);
                }
            } else {
                if (::WaitForSingleObject(static_cast<HANDLE>(stopEvent_), 50U) == WAIT_OBJECT_0) {
                    break;
                }
            }
        }

        if (connected && !stopRequested_.load(std::memory_order_acquire)) {
            (void)ServeSingleClient(hPipe);
            ::DisconnectNamedPipe(hPipe);
        }
    }

    ::CloseHandle(hPipe);
    ::CloseHandle(hConnEv);
}

} // namespace tas
