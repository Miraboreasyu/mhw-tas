// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Dual-Channel IPC Client Implementation
// ============================================================================
#include "studio_ipc_client.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>

#include <atomic>
#include <cstdio>
#include <cstring>

namespace studio {

namespace {

enum class ShmReadStatus : std::uint8_t {
    Ok        = 0,
    Contended = 1,
    Closed    = 2
};

inline ShmReadStatus ReadShmSeqlockReadOnly(const tas::TasShmLayout* shm,
                                            tas::TasShmBody& outBody,
                                            std::uint32_t maxRetries = 32U) noexcept {
    if (!shm) return ShmReadStatus::Closed;
    const auto* seqPtr = reinterpret_cast<const volatile std::uint64_t*>(&shm->seq);
    for (std::uint32_t attempt = 0U; attempt < maxRetries; ++attempt) {
        const std::uint64_t s1 = *seqPtr;
        std::atomic_thread_fence(std::memory_order_acquire);
        if ((s1 & 1ULL) != 0ULL) {
            ::SwitchToThread();
            continue;
        }
        if (shm->magic != tas::kTasShmMagic) {
            return ShmReadStatus::Closed;
        }
        const std::uint32_t ver = shm->version;
        const std::uint32_t bsz = shm->bodySize;
        constexpr std::size_t kV2BodySize = offsetof(tas::TasShmBody, rewind);
        if (ver == 2U) {
            if (bsz == 0U || bsz > kV2BodySize) {
                return ShmReadStatus::Closed;
            }
        } else if (ver == tas::kTasShmVersion) {
            if (bsz != sizeof(tas::TasShmBody)) {
                return ShmReadStatus::Closed;
            }
        } else {
            return ShmReadStatus::Closed;
        }
        const std::size_t copyBytes = (bsz < sizeof(tas::TasShmBody))
            ? static_cast<std::size_t>(bsz)
            : sizeof(tas::TasShmBody);
        std::memcpy(&outBody, &shm->body, copyBytes);
        if (copyBytes < sizeof(tas::TasShmBody)) {
            std::memset(reinterpret_cast<std::uint8_t*>(&outBody) + copyBytes,
                        0,
                        sizeof(tas::TasShmBody) - copyBytes);
            outBody.rewind.status          = static_cast<std::uint8_t>(tas::TasRewindStatus::NoBootDll);
            outBody.rewind.ringOldestFrame = tas::kTasRewindSlotEmpty;
            outBody.rewind.ringNewestFrame = tas::kTasRewindSlotEmpty;
            for (std::size_t i = 0U; i < tas::kTasRewindSlotCount; ++i) {
                outBody.rewind.slotFrames[i] = tas::kTasRewindSlotEmpty;
            }
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        const std::uint64_t s2 = *seqPtr;
        if (s1 == s2) return ShmReadStatus::Ok;
    }
    return ShmReadStatus::Contended;
}

} // namespace

std::uint32_t StudioIpcClient::FindMhwProcessId() noexcept {
    HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0U);
    if (snap == INVALID_HANDLE_VALUE) return 0U;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    std::uint32_t found = 0U;
    if (::Process32FirstW(snap, &pe)) {
        do {
            if (::_wcsicmp(pe.szExeFile, L"MonsterHunterWorld.exe") == 0) {
                found = static_cast<std::uint32_t>(pe.th32ProcessID);
                break;
            }
        } while (::Process32NextW(snap, &pe));
    }
    ::CloseHandle(snap);
    return found;
}

bool StudioIpcClient::Connect(std::uint32_t pid, const char* suffixOrNull) {
    Disconnect();
    if (pid == 0U) {
        lastErr_ = "Invalid PID (0)";
        return false;
    }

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
    pid_      = pid;

    HANDLE hMap = ::OpenFileMappingA(FILE_MAP_READ, FALSE, shmName_.c_str());
    if (!hMap) {
        lastErr_ = "SHM not found (is rng_tas.dll loaded in MHW?)";
        return false;
    }
    const auto* view = static_cast<const tas::TasShmLayout*>(
        ::MapViewOfFile(hMap, FILE_MAP_READ, 0U, 0U, tas::kTasShmSize));
    if (!view) {
        ::CloseHandle(hMap);
        lastErr_ = "MapViewOfFile failed";
        return false;
    }

    tas::TasShmBody testBody{};
    if (ReadShmSeqlockReadOnly(view, testBody, 64U) == ShmReadStatus::Closed) {
        ::UnmapViewOfFile(view);
        ::CloseHandle(hMap);
        lastErr_ = "SHM magic/version mismatch";
        return false;
    }

    HANDLE hEv = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!hEv) {
        ::UnmapViewOfFile(view);
        ::CloseHandle(hMap);
        lastErr_ = "CreateEventW failed";
        return false;
    }

    shmHandle_ = hMap;
    shmView_   = view;
    ioEvent_   = hEv;
    if (!EnsurePipeOpen()) {
        Disconnect();
        return false;
    }

    connected_ = true;
    tas::TasIpcInfoData info{};
    if (!GetInfo(info)) {
        const std::string err = lastErr_.empty() ? "GetInfo handshake failed" : lastErr_;
        Disconnect();
        lastErr_ = err;
        return false;
    }
    remoteInfo_      = info;
    lastPipeProbeMs_ = ::GetTickCount64();
    lastErr_.clear();
    return true;
}

void StudioIpcClient::Disconnect() noexcept {
    connected_      = false;
    autoRecEnabled_ = false;
    autoRecActive_  = false;
    if (pipeHandle_ && pipeHandle_ != INVALID_HANDLE_VALUE) {
        ::CloseHandle(static_cast<HANDLE>(pipeHandle_));
    }
    pipeHandle_ = nullptr;
    if (ioEvent_) {
        ::CloseHandle(static_cast<HANDLE>(ioEvent_));
        ioEvent_ = nullptr;
    }
    if (shmView_) {
        ::UnmapViewOfFile(shmView_);
        shmView_ = nullptr;
    }
    if (shmHandle_) {
        ::CloseHandle(static_cast<HANDLE>(shmHandle_));
        shmHandle_ = nullptr;
    }
    pid_                 = 0U;
    lastRespEditGen_     = 0ULL;
    lastRespTotalFrames_ = 0U;
    remoteInfo_          = tas::TasIpcInfoData{};
}

bool StudioIpcClient::EnsurePipeOpen() {
    if (pipeHandle_ && pipeHandle_ != INVALID_HANDLE_VALUE) return true;
    if (pipeName_.empty()) return false;

    HANDLE hp = INVALID_HANDLE_VALUE;
    DWORD lastErr = 0U;
    for (int attempt = 0; attempt < 25; ++attempt) {
        hp = ::CreateFileA(
            pipeName_.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            0U,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED,
            nullptr);
        if (hp != INVALID_HANDLE_VALUE) break;
        lastErr = ::GetLastError();
        if (lastErr == ERROR_PIPE_BUSY) {
            if (::WaitNamedPipeA(pipeName_.c_str(), 1000U)) {
                hp = ::CreateFileA(pipeName_.c_str(), GENERIC_READ | GENERIC_WRITE,
                                   0U, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
                if (hp != INVALID_HANDLE_VALUE) break;
                lastErr = ::GetLastError();
            }
            break;
        }
        if (lastErr == ERROR_FILE_NOT_FOUND) {
            // Server's PipeThreadEntry may still be executing its first CreateNamedPipeA right after SHM creation.
            ::Sleep(10U);
            continue;
        }
        break;
    }
    if (hp == INVALID_HANDLE_VALUE) {
        char buf[128]{};
        std::snprintf(buf, sizeof(buf), "Pipe open failed (err=%lu)",
                      static_cast<unsigned long>(lastErr));
        lastErr_ = buf;
        return false;
    }
    pipeHandle_ = hp;
    return true;
}

bool StudioIpcClient::CheckPipeAlive() noexcept {
    if (!pipeHandle_ || pipeHandle_ == INVALID_HANDLE_VALUE) return false;
    DWORD avail = 0U;
    if (!::PeekNamedPipe(static_cast<HANDLE>(pipeHandle_), nullptr, 0U, nullptr, &avail, nullptr)) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED || err == ERROR_INVALID_HANDLE) {
            return false;
        }
    }
    return true;
}

bool StudioIpcClient::PollShm(tas::TasShmBody& outBody) noexcept {
    if (!connected_ || !shmView_) return false;

    const ShmReadStatus st = ReadShmSeqlockReadOnly(shmView_, outBody);
    if (st == ShmReadStatus::Closed) {
        Disconnect();
        lastErr_ = "Disconnected (rng_tas unloaded or MHW exited)";
        return false;
    }

    // Periodically probe pipe health (~500ms) so hard MHW crashes without Shutdown() are detected promptly
    const std::uint64_t nowMs = ::GetTickCount64();
    if ((nowMs - lastPipeProbeMs_) >= 500ULL) {
        lastPipeProbeMs_ = nowMs;
        if (!CheckPipeAlive()) {
            Disconnect();
            lastErr_ = "Disconnected (MHW pipe closed)";
            return false;
        }
    }

    // Transient seqlock contention: stay connected and keep last snapshot
    if (st == ShmReadStatus::Ok) {
        autoRecEnabled_ = IsAutoRecEnabled(outBody);
        autoRecActive_  = IsAutoRecActive(outBody);
        return true;
    }
    return false;
}

bool StudioIpcClient::WriteExact(const void* src, std::size_t bytes, std::uint32_t timeoutMs) noexcept {
    if (!pipeHandle_ || pipeHandle_ == INVALID_HANDLE_VALUE || !ioEvent_) return false;
    HANDLE hp = static_cast<HANDLE>(pipeHandle_);
    HANDLE ev = static_cast<HANDLE>(ioEvent_);
    const auto* in = static_cast<const std::uint8_t*>(src);
    std::size_t done = 0U;

    while (done < bytes) {
        ::ResetEvent(ev);
        OVERLAPPED ov{};
        ov.hEvent = ev;
        const DWORD chunk = static_cast<DWORD>((bytes - done > 65536U) ? 65536U : (bytes - done));
        DWORD wr = 0U;
        if (!::WriteFile(hp, in + done, chunk, &wr, &ov)) {
            const DWORD err = ::GetLastError();
            if (err != ERROR_IO_PENDING) return false;
            const DWORD w = ::WaitForSingleObject(ev, timeoutMs);
            if (w != WAIT_OBJECT_0) {
                ::CancelIoEx(hp, &ov);
                ::GetOverlappedResult(hp, &ov, &wr, TRUE);
                return false;
            }
            if (!::GetOverlappedResult(hp, &ov, &wr, FALSE)) return false;
        }
        if (wr == 0U) return false;
        done += wr;
    }
    return true;
}

bool StudioIpcClient::ReadExact(void* dst, std::size_t bytes, std::uint32_t timeoutMs) noexcept {
    if (!pipeHandle_ || pipeHandle_ == INVALID_HANDLE_VALUE || !ioEvent_) return false;
    HANDLE hp = static_cast<HANDLE>(pipeHandle_);
    HANDLE ev = static_cast<HANDLE>(ioEvent_);
    auto* out = static_cast<std::uint8_t*>(dst);
    std::size_t done = 0U;

    while (done < bytes) {
        ::ResetEvent(ev);
        OVERLAPPED ov{};
        ov.hEvent = ev;
        const DWORD chunk = static_cast<DWORD>((bytes - done > 65536U) ? 65536U : (bytes - done));
        DWORD rd = 0U;
        if (!::ReadFile(hp, out + done, chunk, &rd, &ov)) {
            const DWORD err = ::GetLastError();
            if (err != ERROR_IO_PENDING) return false;
            const DWORD w = ::WaitForSingleObject(ev, timeoutMs);
            if (w != WAIT_OBJECT_0) {
                ::CancelIoEx(hp, &ov);
                ::GetOverlappedResult(hp, &ov, &rd, TRUE);
                return false;
            }
            if (!::GetOverlappedResult(hp, &ov, &rd, FALSE)) return false;
        }
        if (rd == 0U) return false;
        done += rd;
    }
    return true;
}

bool StudioIpcClient::CallRpc(tas::TasIpcOp op,
                              const void* payload,
                              std::uint32_t payloadSize,
                              tas::TasIpcRespHeader& outResp,
                              std::vector<std::uint8_t>* outData) {
    outResp = tas::TasIpcRespHeader{};
    if (outData) outData->clear();
    if (!connected_ || !shmView_) {
        lastErr_ = "Not connected";
        return false;
    }
    if (payloadSize > 0U && !payload) {
        lastErr_ = "Null RPC payload";
        return false;
    }
    if (!EnsurePipeOpen()) {
        return false;
    }

    const std::uint32_t reqId = nextReqId_++;
    tas::TasIpcMsgHeader hdr{};
    hdr.magic       = tas::kTasIpcMagic;
    hdr.version     = tas::kTasIpcVersion;
    hdr.op          = static_cast<std::uint16_t>(op);
    hdr.reqId       = reqId;
    hdr.payloadSize = payloadSize;

    if (!WriteExact(&hdr, sizeof(hdr)) ||
        (payloadSize > 0U && !WriteExact(payload, payloadSize))) {
        Disconnect();
        lastErr_ = "Pipe write failed or timed out (disconnected)";
        return false;
    }

    tas::TasIpcMsgHeader replyHdr{};
    if (!ReadExact(&replyHdr, sizeof(replyHdr))) {
        Disconnect();
        lastErr_ = "Pipe read failed or timed out (disconnected)";
        return false;
    }
    if (replyHdr.magic != tas::kTasIpcMagic ||
        replyHdr.version != tas::kTasIpcVersion ||
        replyHdr.op != static_cast<std::uint16_t>(tas::TasIpcOp::Response) ||
        replyHdr.reqId != reqId ||
        replyHdr.payloadSize < sizeof(tas::TasIpcRespHeader) ||
        replyHdr.payloadSize > tas::kTasIpcMaxPayload) {
        Disconnect();
        lastErr_ = "Malformed RPC response envelope";
        return false;
    }

    if (!ReadExact(&outResp, sizeof(outResp))) {
        Disconnect();
        lastErr_ = "Pipe read response header failed";
        return false;
    }
    outResp.message[sizeof(outResp.message) - 1U] = '\0';

    const std::size_t extra = replyHdr.payloadSize - sizeof(outResp);
    if (outResp.dataSize != extra) {
        Disconnect();
        lastErr_ = "RPC response dataSize mismatch";
        return false;
    }
    if (extra > 0U) {
        std::vector<std::uint8_t> tmp(extra);
        if (!ReadExact(tmp.data(), extra)) {
            Disconnect();
            lastErr_ = "Pipe read response payload failed";
            return false;
        }
        if (outData) *outData = std::move(tmp);
    }

    lastRespEditGen_     = outResp.tapeEditGen;
    lastRespTotalFrames_ = outResp.totalFrames;

    const bool ok = (outResp.status == static_cast<std::int32_t>(tas::TasIpcStatus::Ok));
    if (!ok) {
        lastErr_ = outResp.message[0] ? outResp.message : "RPC returned error";
    }
    return ok;
}

bool StudioIpcClient::Ping(std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::Ping, nullptr, 0U, resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::GetInfo(tas::TasIpcInfoData& outInfo) {
    tas::TasIpcRespHeader resp{};
    std::vector<std::uint8_t> data;
    if (!CallRpc(tas::TasIpcOp::GetInfo, nullptr, 0U, resp, &data)) return false;
    if (data.size() < sizeof(tas::TasIpcInfoData)) return false;
    std::memcpy(&outInfo, data.data(), sizeof(outInfo));
    outInfo.tasDir[sizeof(outInfo.tasDir) - 1U]     = '\0';
    outInfo.tapeName[sizeof(outInfo.tapeName) - 1U] = '\0';
    if (outInfo.frameStructSize != sizeof(tas::TasFrame)) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "IPC TasFrame size mismatch (remote=%u, local=%zu)",
                      outInfo.frameStructSize, sizeof(tas::TasFrame));
        lastErr_ = buf;
        return false;
    }
    return true;
}

bool StudioIpcClient::Pause(std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::Pause, nullptr, 0U, resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::Resume(std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::Resume, nullptr, 0U, resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::Stop(std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::Stop, nullptr, 0U, resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::AbortRecord(std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::AbortRecord, nullptr, 0U, resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::RebaselineFp(std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::RebaselineFp, nullptr, 0U, resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::StepFrames(std::uint32_t count, std::string* outMsg) {
    tas::TasIpcStepReq req{ count };
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::StepFrames, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::StartRecord(const char* tapeName, bool viaRestart, std::uint32_t questId,
                                  std::string* outMsg, std::int32_t biqSetId) {
    tas::TasIpcRecPlayReq req{};
    req.questId    = questId;
    req.viaRestart = viaRestart ? 1U : 0U;
    req.biqSetId   = biqSetId;
    if (tapeName) std::snprintf(req.tapeName, sizeof(req.tapeName), "%s", tapeName);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::Record, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::StartPlay(const char* tapeName, bool viaRestart, std::uint32_t questId,
                                std::string* outMsg, std::int32_t biqSetId) {
    tas::TasIpcRecPlayReq req{};
    req.questId    = questId;
    req.viaRestart = viaRestart ? 1U : 0U;
    req.biqSetId   = biqSetId;
    if (tapeName) std::snprintf(req.tapeName, sizeof(req.tapeName), "%s", tapeName);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::Play, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SetFastForward(bool enable, bool hasTarget, std::uint32_t targetFrame,
                                     const char* markerOrNull, std::string* outMsg) {
    tas::TasIpcFfReq req{};
    req.enable      = enable ? 1U : 0U;
    req.hasTarget   = hasTarget ? 1U : 0U;
    req.targetFrame = targetFrame;
    if (markerOrNull) std::snprintf(req.markerName, sizeof(req.markerName), "%s", markerOrNull);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetFastForward, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SetFfMode(std::uint8_t mode, std::uint16_t previewMs, std::string* outMsg) {
    tas::TasIpcSetFfModeReq req{};
    req.ffMode    = static_cast<std::uint32_t>(mode);
    req.previewMs = static_cast<std::uint32_t>(previewMs);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetFfMode, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SetAutoRec(bool enabled, std::string* outMsg) {
    tas::TasIpcSetAutoRecReq req{};
    req.enabled  = enabled ? 1U : 0U;
    req.reserved = 0U;
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetAutoRec, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SetFfMt1x(std::uint8_t mode1x, std::string* outMsg) {
    tas::TasIpcSetFfMt1xReq req{};
    req.mode1x   = static_cast<std::uint32_t>(mode1x);
    req.reserved = 0U;
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetFfMt1x, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SetPlayEndMode(std::uint8_t mode, std::string* outMsg) {
    tas::TasIpcSetPlayEndModeReq req{};
    req.playEndMode = static_cast<std::uint32_t>(mode);
    req.reserved    = 0U;
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetPlayEndMode, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::RenameTape(const char* oldName, const char* newName, std::string* outMsg) {
    tas::TasIpcRenameTapeReq req{};
    if (oldName) std::snprintf(req.oldName, sizeof(req.oldName), "%s", oldName);
    if (newName) std::snprintf(req.newName, sizeof(req.newName), "%s", newName);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::RenameTape, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SetSlowMo(std::uint32_t factor, std::string* outMsg) {
    tas::TasIpcSlowMoReq req{ factor };
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetSlowMo, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::RequestRestart(std::uint32_t questId, std::uint8_t postAction,
                                     std::string* outMsg, std::int32_t biqSetId) {
    tas::TasIpcRestartReq req{};
    req.questId    = questId;
    req.postAction = postAction;
    req.biqSetId   = biqSetId;
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::RequestRestart, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::RerunTo(std::uint32_t targetFrame, bool useTurbo, std::uint32_t questId,
                              std::string* outMsg, std::int32_t biqSetId) {
    tas::TasIpcRerunToReq req{};
    req.targetFrame = targetFrame;
    req.questId     = questId;
    req.useTurbo    = useTurbo ? 1U : 0U;
    req.biqSetId    = biqSetId;
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::RerunTo, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::StepUntil(const tas::TasCondStepSpec& spec, std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::StepUntil, &spec, sizeof(spec), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::CancelStepUntil(std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::CancelStepUntil, nullptr, 0U, resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::TakeOverRecord(bool startPaused, std::uint32_t slowFactor, std::string* outMsg) {
    tas::TasIpcTakeOverReq req{};
    req.slowFactor  = slowFactor;
    req.startPaused = startPaused ? 1U : 0U;
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::TakeOverRecord, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SetTargetFps(float targetFps, std::string* outMsg) {
    tas::TasIpcFpsReq req{ targetFps };
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetTargetFps, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SetLatch(const tas::TasShmLatchPod& pod, std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetLatch, &pod, sizeof(pod), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::ClearLatch(std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::ClearLatch, nullptr, 0U, resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SaveTape(const char* tapeName, std::string* outMsg) {
    tas::TasIpcTapeNameReq req{};
    if (tapeName) std::snprintf(req.tapeName, sizeof(req.tapeName), "%s", tapeName);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SaveTape, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::LoadTape(const char* tapeName, std::string* outMsg) {
    tas::TasIpcTapeNameReq req{};
    if (tapeName) std::snprintf(req.tapeName, sizeof(req.tapeName), "%s", tapeName);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::LoadTape, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::GetTapeMeta(tas::TasTapeMeta& outMeta) {
    tas::TasIpcRespHeader resp{};
    std::vector<std::uint8_t> data;
    if (!CallRpc(tas::TasIpcOp::GetTapeMeta, nullptr, 0U, resp, &data) || data.empty()) {
        return false;
    }
    std::string text(reinterpret_cast<const char*>(data.data()), data.size());
    tas::PagedFrameBuffer dummyFrames;
    std::vector<tas::TasTapeMarker> dummyMarkers;
    tas::TasTapeMeta parsed{};
    if (!tas::ParseTapeMtas(text, dummyFrames, parsed, dummyMarkers, nullptr)) {
        return false;
    }
    outMeta = std::move(parsed);
    return true;
}

bool StudioIpcClient::GetFramesRange(std::uint32_t startFrame, std::uint32_t count,
                                     std::vector<tas::TasFrame>& outFrames) {
    outFrames.clear();
    tas::TasIpcFramesRangeReq req{ startFrame, count };
    tas::TasIpcRespHeader resp{};
    std::vector<std::uint8_t> data;
    if (!CallRpc(tas::TasIpcOp::GetFramesRange, &req, sizeof(req), resp, &data)) return false;
    const std::size_t n = data.size() / sizeof(tas::TasFrame);
    outFrames.resize(n);
    if (n > 0U) {
        std::memcpy(outFrames.data(), data.data(), n * sizeof(tas::TasFrame));
    }
    return true;
}

bool StudioIpcClient::SetFramesRange(std::uint32_t startFrame, const tas::TasFrame* frames,
                                     std::uint32_t count, std::string* outMsg) {
    if (!frames || count == 0U || count > tas::kTasIpcMaxFrameBatch) return false;
    std::vector<std::uint8_t> buf(sizeof(tas::TasIpcFramesRangeReq) + static_cast<std::size_t>(count) * sizeof(tas::TasFrame));
    tas::TasIpcFramesRangeReq req{ startFrame, count };
    std::memcpy(buf.data(), &req, sizeof(req));
    std::memcpy(buf.data() + sizeof(req), frames, static_cast<std::size_t>(count) * sizeof(tas::TasFrame));
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetFramesRange, buf.data(), static_cast<std::uint32_t>(buf.size()), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::InsertFrames(std::uint32_t atFrame, std::uint32_t count,
                                   const tas::TasFrame* framesOrNull, std::string* outMsg) {
    if (count == 0U || count > tas::kTasIpcMaxFrameBatch) return false;
    const std::size_t extra = framesOrNull ? (static_cast<std::size_t>(count) * sizeof(tas::TasFrame)) : 0U;
    std::vector<std::uint8_t> buf(sizeof(tas::TasIpcFramesRangeReq) + extra);
    tas::TasIpcFramesRangeReq req{ atFrame, count };
    std::memcpy(buf.data(), &req, sizeof(req));
    if (framesOrNull) std::memcpy(buf.data() + sizeof(req), framesOrNull, extra);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::InsertFrames, buf.data(), static_cast<std::uint32_t>(buf.size()), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::DeleteFrames(std::uint32_t atFrame, std::uint32_t count, std::string* outMsg) {
    tas::TasIpcFramesRangeReq req{ atFrame, count };
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::DeleteFrames, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::TruncateFrames(std::uint32_t newCount, std::string* outMsg) {
    tas::TasIpcTruncateReq req{ newCount };
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::TruncateFrames, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::GetMarkers(std::vector<tas::TasTapeMarker>& outMarkers) {
    outMarkers.clear();
    tas::TasIpcRespHeader resp{};
    std::vector<std::uint8_t> data;
    if (!CallRpc(tas::TasIpcOp::GetMarkers, nullptr, 0U, resp, &data)) return false;
    const std::size_t n = data.size() / sizeof(tas::TasIpcMarkerEntry);
    outMarkers.reserve(n);
    const auto* entries = reinterpret_cast<const tas::TasIpcMarkerEntry*>(data.data());
    for (std::size_t i = 0U; i < n; ++i) {
        tas::TasTapeMarker mk{};
        mk.frame = entries[i].frame;
        char nm[65]{};
        std::memcpy(nm, entries[i].name, 64U);
        mk.name = nm;
        outMarkers.push_back(std::move(mk));
    }
    return true;
}

bool StudioIpcClient::SetMarker(std::uint32_t frame, const char* name, std::string* outMsg) {
    tas::TasIpcMarkerEntry req{};
    req.frame = frame;
    if (name) std::snprintf(req.name, sizeof(req.name), "%s", name);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetMarker, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::DeleteMarker(const char* name, std::string* outMsg) {
    tas::TasIpcMarkerEntry req{};
    if (name) std::snprintf(req.name, sizeof(req.name), "%s", name);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::DeleteMarker, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SetSweetspot(const char* spec, std::string* outMsg) {
    tas::TasIpcTextReq req{};
    if (spec) std::snprintf(req.text, sizeof(req.text), "%s", spec);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetSweetspot, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::ExecMiraCmd(const char* cmdLine, std::string* outMsg) {
    tas::TasIpcTextReq req{};
    if (cmdLine) std::snprintf(req.text, sizeof(req.text), "%s", cmdLine);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::ExecMiraCmd, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::GetBetterInqSets(std::vector<tas::TasIpcBiqSetEntry>& outSets) {
    outSets.clear();
    tas::TasIpcRespHeader resp{};
    std::vector<std::uint8_t> data;
    if (!CallRpc(tas::TasIpcOp::GetBetterInqSets, nullptr, 0U, resp, &data)) return false;
    const std::size_t n = data.size() / sizeof(tas::TasIpcBiqSetEntry);
    outSets.resize(n);
    if (n > 0U) {
        std::memcpy(outSets.data(), data.data(), n * sizeof(tas::TasIpcBiqSetEntry));
        for (auto& e : outSets) {
            e.name[sizeof(e.name) - 1U]         = '\0';
            e.foodName[sizeof(e.foodName) - 1U] = '\0';
        }
    }
    return true;
}

bool StudioIpcClient::SetTapeBiqMeta(const tas::TasIpcSetTapeBiqReq& req, std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetTapeBiqMeta, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::ApplyTapeRng(const char* tapeNameOrNull, std::string* outMsg) {
    tas::TasIpcTextReq req{};
    if (tapeNameOrNull) std::snprintf(req.text, sizeof(req.text), "%s", tapeNameOrNull);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::ApplyTapeRng, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::StampTapeEquip(const char* tapeNameOrNull, std::string* outMsg) {
    tas::TasIpcTextReq req{};
    if (tapeNameOrNull) std::snprintf(req.text, sizeof(req.text), "%s", tapeNameOrNull);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::StampTapeEquip, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::StampEquipFromBiq(std::int32_t setIdOrAuto,
                                        const char* tapeNameOrNull,
                                        std::string* outMsg) {
    tas::TasIpcStampBiqEquipReq req{};
    req.setId = setIdOrAuto;
    if (tapeNameOrNull) std::snprintf(req.tapeName, sizeof(req.tapeName), "%s", tapeNameOrNull);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::StampEquipFromBiq, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SetEquipConfig(int applyEquip, int applyLayered, int applyItems, int embedOnRecord,
                                     bool clearTapeEquip, std::string* outMsg) {
    tas::TasIpcEquipConfigReq req{};
    req.applyEquip     = (applyEquip < 0)    ? 0xFFU : (applyEquip ? 1U : 0U);
    req.applyLayered   = (applyLayered < 0)  ? 0xFFU : (applyLayered ? 1U : 0U);
    req.applyItems     = (applyItems < 0)    ? 0xFFU : (applyItems ? 1U : 0U);
    req.embedOnRecord  = (embedOnRecord < 0) ? 0xFFU : (embedOnRecord ? 1U : 0U);
    req.clearTapeEquip = clearTapeEquip ? 1U : 0U;
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetEquipConfig, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::RewindTo(std::uint32_t targetFrame,
                               bool spliceAfter,
                               bool allowRerunFallback,
                               std::string* outMsg) {
    tas::TasIpcRewindToReq req{};
    req.targetFrame        = targetFrame;
    req.spliceAfter        = spliceAfter ? 1U : 0U;
    req.allowRerunFallback = allowRerunFallback ? 1U : 0U;
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::RewindTo, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SaveStateSlot(std::uint32_t slot,
                                    const char* labelOrNull,
                                    std::string* outMsg) {
    tas::TasIpcStateSlotReq req{};
    req.slot = slot;
    if (labelOrNull) std::snprintf(req.label, sizeof(req.label), "%s", labelOrNull);
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SaveStateSlot, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::LoadStateSlot(std::uint32_t slot, std::string* outMsg) {
    tas::TasIpcStateSlotReq req{};
    req.slot = slot;
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::LoadStateSlot, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::RewindClear(std::string* outMsg) {
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::RewindClear, nullptr, 0U, resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::RewindSetConfig(std::uint32_t budgetMb,
                                      std::uint16_t intervalF,
                                      std::uint8_t enabled,
                                      std::uint8_t diagScan,
                                      std::string* outMsg) {
    tas::TasIpcRewindCfgReq req{};
    req.budgetMb  = budgetMb;
    req.intervalF = intervalF;
    req.enabled   = enabled;
    req.diagScan  = diagScan;
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::RewindSetConfig, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

bool StudioIpcClient::SetFreeCam(int enableOpt,
                                 int pauseOnlyOpt,
                                 int invertYOpt,
                                 bool resetNow,
                                 float mouseSens,
                                 float stickSens,
                                 float zoomStep,
                                 std::string* outMsg) {
    tas::TasIpcSetFreeCamReq req{};
    req.enableOpt    = (enableOpt < 0)    ? 0xFFU : (enableOpt ? 1U : 0U);
    req.pauseOnlyOpt = (pauseOnlyOpt < 0) ? 0xFFU : (pauseOnlyOpt ? 1U : 0U);
    req.invertYOpt   = (invertYOpt < 0)   ? 0xFFU : (invertYOpt ? 1U : 0U);
    req.resetNow     = resetNow ? 1U : 0U;
    req.mouseSens    = mouseSens;
    req.stickSens    = stickSens;
    req.zoomStep     = zoomStep;
    tas::TasIpcRespHeader resp{};
    const bool ok = CallRpc(tas::TasIpcOp::SetFreeCam, &req, sizeof(req), resp);
    if (outMsg) *outMsg = resp.message;
    return ok;
}

} // namespace studio
