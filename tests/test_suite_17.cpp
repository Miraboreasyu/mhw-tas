// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 17
// ============================================================================
#include "test_common.h"

// ---- Test 33: Real Win32 64KB Seqlock SHM + Overlapped Named Pipe RPC Round-Trip ----

bool Test_IpcShmAndNamedPipeRoundTrip() {
    std::printf("[TEST 33] Real Win32 64KB Seqlock SHM + Overlapped Named Pipe RPC...\n");

    struct MockRpcTarget {
        std::vector<tas::TasFrame> frames;
        std::uint64_t              editGen = 1ULL;
        std::uint32_t              rpcCount = 0U;
    } target{};

    auto dispatch = [](tas::TasIpcRpcInvocation& inv, void* ctx) noexcept {
        auto* t = static_cast<MockRpcTarget*>(ctx);
        ++t->rpcCount;
        if (inv.op == tas::TasIpcOp::SetFramesRange && inv.reqPayload.size() >= sizeof(tas::TasIpcFramesRangeReq)) {
            tas::TasIpcFramesRangeReq req{};
            std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            const std::size_t need = sizeof(req) + static_cast<std::size_t>(req.count) * sizeof(tas::TasFrame);
            if (inv.reqPayload.size() >= need) {
                const auto* src = reinterpret_cast<const tas::TasFrame*>(inv.reqPayload.data() + sizeof(req));
                if (req.startFrame + req.count > t->frames.size()) {
                    t->frames.resize(req.startFrame + req.count);
                }
                for (std::uint32_t i = 0U; i < req.count; ++i) {
                    t->frames[req.startFrame + i] = src[i];
                }
                ++t->editGen;
                inv.respHeader.status      = static_cast<std::int32_t>(tas::TasIpcStatus::Ok);
                inv.respHeader.tapeEditGen = t->editGen;
                inv.respHeader.totalFrames = static_cast<std::uint32_t>(t->frames.size());
                std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "set ok");
                return;
            }
        } else if (inv.op == tas::TasIpcOp::GetFramesRange && inv.reqPayload.size() >= sizeof(tas::TasIpcFramesRangeReq)) {
            tas::TasIpcFramesRangeReq req{};
            std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            const std::uint32_t n = (req.startFrame < t->frames.size())
                ? (std::min<std::uint32_t>(req.count, static_cast<std::uint32_t>(t->frames.size()) - req.startFrame))
                : 0U;
            inv.respData.resize(static_cast<std::size_t>(n) * sizeof(tas::TasFrame));
            if (n > 0U) {
                std::memcpy(inv.respData.data(), t->frames.data() + req.startFrame, inv.respData.size());
            }
            inv.respHeader.status      = static_cast<std::int32_t>(tas::TasIpcStatus::Ok);
            inv.respHeader.tapeEditGen = t->editGen;
            inv.respHeader.totalFrames = static_cast<std::uint32_t>(t->frames.size());
            std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "get ok");
            return;
        }
        inv.respHeader.status = static_cast<std::int32_t>(tas::TasIpcStatus::UnsupportedOp);
    };

    const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
    tas::TasIpcServer srv;
    EXPECT(srv.Start(pid, dispatch, &target, "ut33"), "Test 33: TasIpcServer::Start failed");

    // 1. Verify 64KB Seqlock SHM publish + read
    tas::TasShmBody pub{};
    pub.pid = pid;
    pub.curFrame = 42U;
    pub.totalFrames = 100U;
    pub.flags = tas::kShmFlagPaused | tas::kShmFlagHasTelemetry;
    pub.telemetry.hasFatalis = 1U;
    pub.telemetry.emCurHp = 54321.0f;
    pub.fpRing[0].frame = 41U;
    pub.fpRing[0].stateHash32 = 0x12345678U;
    pub.fpRingWriteCount = 1ULL;
    std::snprintf(pub.tapeName, sizeof(pub.tapeName), "ut33_tape");
    srv.PublishShm(pub);

    HANDLE hMap = ::OpenFileMappingA(FILE_MAP_READ, FALSE, srv.ShmName().c_str());
    EXPECT(hMap != nullptr, "Test 33: OpenFileMappingA failed");
    const auto* shm = static_cast<const tas::TasShmLayout*>(::MapViewOfFile(hMap, FILE_MAP_READ, 0U, 0U, tas::kTasShmSize));
    EXPECT(shm != nullptr, "Test 33: MapViewOfFile failed");
    tas::TasShmBody got{};
    EXPECT(tas::TasIpcServer::ReadShmSeqlock(shm, got), "Test 33: ReadShmSeqlock failed");
    EXPECT(got.curFrame == 42U && got.totalFrames == 100U &&
           got.telemetry.emCurHp == 54321.0f &&
           got.fpRing[0].stateHash32 == 0x12345678U &&
           std::strcmp(got.tapeName, "ut33_tape") == 0,
           "Test 33: SHM snapshot content mismatch");
    ::UnmapViewOfFile(shm);
    ::CloseHandle(hMap);

    // 2. Real Win32 Named Pipe client thread sending Ping + SetFramesRange + GetFramesRange
    struct ClientCtx {
        std::string pipeName;
        bool        ok = false;
    } cctx{ srv.PipeName(), false };

    auto clientThreadFn = [](void* p) -> DWORD {
        auto* c = static_cast<ClientCtx*>(p);
        HANDLE hp = INVALID_HANDLE_VALUE;
        for (int tries = 0; tries < 50; ++tries) {
            hp = ::CreateFileA(c->pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0U, nullptr, OPEN_EXISTING, 0U, nullptr);
            if (hp != INVALID_HANDLE_VALUE) break;
            ::Sleep(10);
        }
        if (hp == INVALID_HANDLE_VALUE) return 1U;

        auto roundTrip = [&](tas::TasIpcOp op, std::uint32_t reqId,
                             const void* payload, std::uint32_t payloadSz,
                             tas::TasIpcRespHeader& outResp,
                             std::vector<std::uint8_t>& outData) -> bool {
            tas::TasIpcMsgHeader h{};
            h.magic = tas::kTasIpcMagic;
            h.version = tas::kTasIpcVersion;
            h.op = static_cast<std::uint16_t>(op);
            h.reqId = reqId;
            h.payloadSize = payloadSz;
            DWORD wr = 0U;
            if (!::WriteFile(hp, &h, sizeof(h), &wr, nullptr) || wr != sizeof(h)) return false;
            if (payloadSz > 0U && (!::WriteFile(hp, payload, payloadSz, &wr, nullptr) || wr != payloadSz)) return false;

            tas::TasIpcMsgHeader rh{};
            DWORD rd = 0U;
            if (!::ReadFile(hp, &rh, sizeof(rh), &rd, nullptr) || rd != sizeof(rh)) return false;
            if (rh.magic != tas::kTasIpcMagic || rh.op != static_cast<std::uint16_t>(tas::TasIpcOp::Response) ||
                rh.reqId != reqId || rh.payloadSize < sizeof(tas::TasIpcRespHeader)) return false;
            if (!::ReadFile(hp, &outResp, sizeof(outResp), &rd, nullptr) || rd != sizeof(outResp)) return false;
            const std::size_t extra = rh.payloadSize - sizeof(outResp);
            outData.resize(extra);
            if (extra > 0U && (!::ReadFile(hp, outData.data(), static_cast<DWORD>(extra), &rd, nullptr) || rd != extra)) return false;
            return true;
        };

        tas::TasIpcRespHeader resp{};
        std::vector<std::uint8_t> data;
        // Ping (handled directly on pipe thread without waiting on main thread!)
        if (!roundTrip(tas::TasIpcOp::Ping, 1U, nullptr, 0U, resp, data) ||
            resp.status != static_cast<std::int32_t>(tas::TasIpcStatus::Ok) ||
            std::strcmp(resp.message, "pong") != 0) {
            ::CloseHandle(hp);
            return 2U;
        }
        // SetFramesRange (2 frames at 0)
        std::vector<std::uint8_t> setBuf(sizeof(tas::TasIpcFramesRangeReq) + 2U * sizeof(tas::TasFrame), 0U);
        tas::TasIpcFramesRangeReq sr{ 0U, 2U };
        std::memcpy(setBuf.data(), &sr, sizeof(sr));
        tas::TasFrame f[2]{};
        f[0].pad[0].on = tas::kPadBitY;
        f[1].pad[0].on = tas::kPadBitB;
        f[1].camYaw    = 123.5f;
        std::memcpy(setBuf.data() + sizeof(sr), f, sizeof(f));
        if (!roundTrip(tas::TasIpcOp::SetFramesRange, 2U, setBuf.data(), static_cast<std::uint32_t>(setBuf.size()), resp, data) ||
            resp.status != static_cast<std::int32_t>(tas::TasIpcStatus::Ok) ||
            resp.totalFrames != 2U || resp.tapeEditGen != 2ULL) {
            ::CloseHandle(hp);
            return 3U;
        }
        // GetFramesRange (read back)
        tas::TasIpcFramesRangeReq gr{ 0U, 2U };
        if (!roundTrip(tas::TasIpcOp::GetFramesRange, 3U, &gr, sizeof(gr), resp, data) ||
            resp.status != static_cast<std::int32_t>(tas::TasIpcStatus::Ok) ||
            data.size() != 2U * sizeof(tas::TasFrame)) {
            ::CloseHandle(hp);
            return 4U;
        }
        tas::TasFrame gotF[2]{};
        std::memcpy(gotF, data.data(), sizeof(gotF));
        if (gotF[0].pad[0].on != tas::kPadBitY || gotF[1].pad[0].on != tas::kPadBitB || gotF[1].camYaw != 123.5f) {
            ::CloseHandle(hp);
            return 5U;
        }
        ::CloseHandle(hp);
        c->ok = true;
        return 0U;
    };

    HANDLE hCli = ::CreateThread(nullptr, 0U, clientThreadFn, &cctx, 0U, nullptr);
    EXPECT(hCli != nullptr, "Test 33: CreateThread failed");
    const std::uint64_t tStart = ::GetTickCount64();
    while (::WaitForSingleObject(hCli, 5U) == WAIT_TIMEOUT && (::GetTickCount64() - tStart) < 3000ULL) {
        (void)srv.PumpMainThreadRpc();
    }
    DWORD cliRc = 99U;
    ::GetExitCodeThread(hCli, &cliRc);
    ::CloseHandle(hCli);
    EXPECT(cliRc == 0U && cctx.ok && target.rpcCount == 2U,
           "Test 33: Named Pipe RPC client failed (rc=%lu, ok=%d, rpcCount=%u)",
           static_cast<unsigned long>(cliRc), cctx.ok ? 1 : 0, target.rpcCount);

    // 3. Clean fast shutdown (< 1000ms)
    const std::uint64_t stop0 = ::GetTickCount64();
    srv.Stop();
    const std::uint64_t stopMs = ::GetTickCount64() - stop0;
    EXPECT(!srv.IsRunning() && stopMs < 1000ULL, "Test 33: Stop took too long (%llu ms)",
           static_cast<unsigned long long>(stopMs));

    std::printf("[PASS] Win32 64KB Seqlock SHM + Overlapped Named Pipe RPC round-trip & clean shutdown (%llums) verified!\n",
                static_cast<unsigned long long>(stopMs));
    return true;
}

// ---- Test 34: End-to-End `StudioIpcClient` <-> Live `TasEngine` Dual-Channel IPC Round-Trip ----

bool Test_StudioIpcClientFullRoundTrip() {
    std::printf("[TEST 34] End-to-End StudioIpcClient <-> Live TasEngine IPC Round-Trip...\n");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 34: VirtualAlloc reserve failed");

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

    struct SynthStub {
        std::size_t  epilogueLen;
        std::uint8_t epilogue[8];
    };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } },
        { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } },
        { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } },
        { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } },
        { 1U, { 0xC3 } }, { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
        { 1U, { 0xC3 } }, { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 34: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
    }

    MhwRngHostApi fakeHost{};
    fakeHost.apiVersion      = kMhwRngApiVersion;
    fakeHost.structSize      = sizeof(MhwRngHostApi);
    fakeHost.exeBase         = exeBase;
    fakeHost.exeEnd          = exeEnd;
    fakeHost.GetSubPluginDir = &Fake_GetSubPluginDir;
    fakeHost.Log             = &Fake_Log;
    fakeHost.ChatPrint       = &Fake_ChatPrint;
    fakeHost.ChatPrintf      = &Fake_ChatPrintf;
    fakeHost.ChatPrintAsync  = &Fake_ChatPrintAsync;
    fakeHost.ChatPrintfAsync = &Fake_ChatPrintfAsync;
    fakeHost.SetEngineMode   = &Fake_SetEngineMode;
    fakeHost.GetEngineMode   = &Fake_GetEngineMode;
    fakeHost.ResetEpoch      = &Fake_ResetEpoch;
    fakeHost.GetMasterSeed   = &Fake_GetMasterSeed;
    fakeHost.ExecuteCommand  = &Fake_ExecuteCommand;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 34: TasEngine::Init failed");
    std::uint64_t tickSeq = 1ULL;
    eng.OnHostMainThreadTick(tickSeq); // Initial SHM publish

    const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
    struct StudioClientOutcome {
        std::uint32_t pid = 0U;
        int           failStep = 0;
        std::string   err;
    } out{ pid, 0, "" };

    std::atomic<bool> cliDone{ false };
    std::thread cliThread([&]() {
        struct DoneGuard {
            std::atomic<bool>& flag;
            ~DoneGuard() { flag.store(true, std::memory_order_release); }
        } guard{ cliDone };
        studio::StudioIpcClient cli;
        if (!cli.Connect(out.pid)) {
            out.failStep = 1;
            out.err = cli.LastError();
            return;
        }
        tas::TasIpcInfoData info{};
        if (!cli.GetInfo(info) || info.pid != out.pid || info.frameStructSize != sizeof(tas::TasFrame)) {
            out.failStep = 2;
            out.err = cli.LastError();
            return;
        }
        tas::TasShmBody shm{};
        if (!cli.PollShm(shm) || shm.pid != out.pid) {
            out.failStep = 3;
            out.err = cli.LastError();
            return;
        }

        // Write 5 frames via SetFramesRange
        tas::TasFrame initFrames[5]{};
        for (int i = 0; i < 5; ++i) {
            initFrames[i].pad[0].on = static_cast<std::uint32_t>(tas::kPadBitY + i);
            initFrames[i].flags     = tas::kTasFrameFlagHasPad0;
        }
        if (!cli.SetFramesRange(0U, initFrames, 5U)) {
            out.failStep = 4;
            out.err = cli.LastError();
            return;
        }

        // Read back 5 frames
        std::vector<tas::TasFrame> got;
        if (!cli.GetFramesRange(0U, 5U, got) || got.size() != 5U ||
            got[0].pad[0].on != tas::kPadBitY || got[4].pad[0].on != tas::kPadBitY + 4U) {
            out.failStep = 5;
            out.err = cli.LastError();
            return;
        }

        // Insert 2 frames at index 2
        tas::TasFrame ins[2]{};
        ins[0].pad[0].on = tas::kPadBitRT;
        ins[1].pad[0].on = tas::kPadBitLT;
        if (!cli.InsertFrames(2U, 2U, ins)) {
            out.failStep = 6;
            out.err = cli.LastError();
            return;
        }
        // Delete 1 frame at index 1 -> total = 6
        if (!cli.DeleteFrames(1U, 1U)) {
            out.failStep = 7;
            out.err = cli.LastError();
            return;
        }
        // Truncate to 4 frames -> total = 4
        if (!cli.TruncateFrames(4U)) {
            out.failStep = 8;
            out.err = cli.LastError();
            return;
        }
        if (!cli.GetFramesRange(0U, 10U, got) || got.size() != 4U ||
            got[1].pad[0].on != tas::kPadBitRT || got[2].pad[0].on != tas::kPadBitLT) {
            out.failStep = 9;
            out.err = "post-edit frame layout mismatch";
            return;
        }

        // Marker Add / Get / Delete
        std::vector<tas::TasTapeMarker> mks;
        if (!cli.SetMarker(2U, "p1_tcs") || !cli.GetMarkers(mks) ||
            mks.size() != 1U || mks[0].frame != 2U || mks[0].name != "p1_tcs") {
            out.failStep = 10;
            out.err = cli.LastError();
            return;
        }
        if (!cli.DeleteMarker("p1_tcs") || !cli.GetMarkers(mks) || !mks.empty()) {
            out.failStep = 11;
            out.err = cli.LastError();
            return;
        }

        // Sweetspot live mode switch + SHM verify
        if (!cli.SetSweetspot("seq 101 hold")) {
            out.failStep = 12;
            out.err = cli.LastError();
            return;
        }
        ::Sleep(25U);
        if (!cli.PollShm(shm) || std::strcmp(shm.sweetspotMode, "seq 101 hold") != 0) {
            out.failStep = 13;
            out.err = std::string("sweetspot SHM mismatch: ") + shm.sweetspotMode;
            return;
        }

        // Input Latch set + SHM verify + clear
        tas::TasShmLatchPod pod{};
        pod.armed          = 1U;
        pod.holdPadButtons = tas::kPadBitY;
        pod.pulseHotbar    = tas::kHotbarBitK1;
        if (!cli.SetLatch(pod)) {
            out.failStep = 14;
            out.err = cli.LastError();
            return;
        }
        ::Sleep(25U);
        if (!cli.PollShm(shm) || shm.latch.armed == 0U ||
            shm.latch.holdPadButtons != tas::kPadBitY || shm.latch.pulseHotbar != tas::kHotbarBitK1) {
            out.failStep = 15;
            out.err = "latch SHM mismatch";
            return;
        }
        if (!cli.ClearLatch()) {
            out.failStep = 16;
            out.err = cli.LastError();
            return;
        }

        // Raw MIRA command dispatch (routed through host->ExecuteCommand on main thread)
        const std::uint32_t thkBefore = g_mockThkResets;
        if (!cli.ExecMiraCmd("thk reset") || g_mockThkResets != thkBefore + 1U) {
            out.failStep = 17;
            out.err = cli.LastError();
            return;
        }

        cli.Disconnect();
    });

    const std::uint64_t t0 = ::GetTickCount64();
    while (!cliDone.load(std::memory_order_acquire) && (::GetTickCount64() - t0) < 4000ULL) {
        eng.OnHostMainThreadTick(++tickSeq);
        ::Sleep(2U);
    }
    cliThread.join();
    eng.Shutdown();
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    EXPECT(out.failStep == 0, "Test 34: StudioIpcClient failed at step %d (%s)", out.failStep, out.err.c_str());
    std::printf("[PASS] End-to-End StudioIpcClient <-> Live TasEngine IPC verified (17 checks)!\n");
    return true;
}

// ---- Test 35: Phase 1 Code Review Hardening Regressions (P0/P1/P2) ----

bool Test_Phase1CodeReviewRegressions() {
    std::printf("[TEST 35] Phase 1 Code Review Hardening Regressions (P0/P1/P2)...\n");

    // 1. P2-1: CondStep edge cases (already-overcharged frame & Fatalis spawn 0->maxHp flinch)
    {
        tas::TasTelemetrySnapshot s0{}, s1{};
        s0.hasGsWeapon = 1U; s0.gsChargeLevel = 3; s0.gsChargeTimer = 3.10f; s0.gsOverchargeTime = 3.00f;
        s1 = s0; s1.gsChargeTimer = 3.12f; s1.frame = 1U;
        tas::TasCondStepSpec ocSpec{ tas::TasCondStepKind::GsOverchargeMargin, {}, 3U, 10U };
        const auto ocRes = tas::EvaluateCondStep(ocSpec, s0, s0, s1, false, 1U);
        EXPECT(!ocRes.triggered, "Test 35: already-overcharged frame must NOT falsely trigger GsOverchargeMargin");

        tas::TasTelemetrySnapshot f0{}, f1{};
        f0.hasFatalis = 1U; f0.emHeadFlinchMaxHp = 0.0f; f0.emHeadFlinchCurHp = 0.0f;
        f1.hasFatalis = 1U; f1.emHeadFlinchMaxHp = 1350.0f; f1.emHeadFlinchCurHp = 1350.0f; f1.frame = 1U;
        tas::TasCondStepSpec flSpec{ tas::TasCondStepKind::EmHeadFlinch, {}, 0U, 10U };
        const auto flRes = tas::EvaluateCondStep(flSpec, f0, f0, f1, false, 1U);
        EXPECT(!flRes.triggered, "Test 35: Fatalis spawn 0->maxHp must NOT falsely trigger EmHeadFlinch");
    }

    // 2. P0-1: TasIpcServer::SubmitRpcToMainThread shared_ptr lifetime safety under stop while RPC in-flight
    {
        std::atomic<bool> inDispatch{ false };
        std::atomic<bool> allowExit{ false };
        struct SlowCtx {
            std::atomic<bool>* inDispatch;
            std::atomic<bool>* allowExit;
        } sctx{ &inDispatch, &allowExit };

        auto slowDispatch = [](tas::TasIpcRpcInvocation& inv, void* ctx) noexcept {
            auto* c = static_cast<SlowCtx*>(ctx);
            c->inDispatch->store(true, std::memory_order_release);
            while (!c->allowExit->load(std::memory_order_acquire)) {
                ::Sleep(2U);
            }
            inv.respHeader.status = static_cast<std::int32_t>(tas::TasIpcStatus::Ok);
            std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "late ok");
        };

        const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
        tas::TasIpcServer srv;
        EXPECT(srv.Start(pid, slowDispatch, &sctx, "ut35"), "Test 35: slow server Start failed");
        tas::TasShmBody pub{};
        pub.pid = pid;
        srv.PublishShm(pub);

        std::thread cliThr([&]() {
            studio::StudioIpcClient cli;
            for (int tries = 0; tries < 40 && !inDispatch.load(std::memory_order_acquire); ++tries) {
                if (cli.Connect(pid, "ut35")) {
                    // Connect() invokes GetInfo -> enters slowDispatch; srv.SignalStop() will abort cleanly without UAF!
                    cli.Disconnect();
                    break;
                }
                if (inDispatch.load(std::memory_order_acquire)) break;
                ::Sleep(10U);
            }
        });

        // Pump on a helper thread so we can stop server while slowDispatch is still running
        std::thread pumpThr([&]() {
            const std::uint64_t t0 = ::GetTickCount64();
            while (!inDispatch.load(std::memory_order_acquire) && (::GetTickCount64() - t0) < 2000ULL) {
                (void)srv.PumpMainThreadRpc();
                ::Sleep(2U);
            }
        });

        const std::uint64_t w0 = ::GetTickCount64();
        while (!inDispatch.load(std::memory_order_acquire) && (::GetTickCount64() - w0) < 2000ULL) {
            ::Sleep(2U);
        }
        const bool enteredDispatch = inDispatch.load(std::memory_order_acquire);

        // Trigger SignalStop() BEFORE slowDispatch finishes -> pipe thread wakes cleanly without touching req->inv!
        srv.SignalStop();
        cliThr.join();
        // Now let slowDispatch finish writing to its own shared_ptr<PendingRpc> (zero stack UAF / zero closed-handle SetEvent!)
        allowExit.store(true, std::memory_order_release);
        pumpThr.join();
        srv.JoinAndCleanup();
        EXPECT(enteredDispatch, "Test 35: slowDispatch never entered");
    }

    // 3. P0-2 / P1-2 / P2-2: ExecMiraCmd blocks reload/unload, sparse SetFramesRange rejected, SetLatch sanitized,
    //    and EditSetFramesRange does NOT silently overwrite disk `.mtas` on Stop()!
    {
        constexpr std::size_t kFakeImageSize = 0x05200000U;
        auto* fakeExe = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "Test 35: VirtualAlloc reserve failed");
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeImageSize;

        struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub kStubs[tas::addr::kHookCount] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } },
        { 1U, { 0xC3 } }, { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
        { 1U, { 0xC3 } }, { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } }
        };
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
                   "Test 35: commit hook page %zu failed", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
        }

        MhwRngHostApi fakeHost{};
        fakeHost.apiVersion      = kMhwRngApiVersion;
        fakeHost.structSize      = sizeof(MhwRngHostApi);
        fakeHost.exeBase         = exeBase;
        fakeHost.exeEnd          = exeEnd;
        fakeHost.GetSubPluginDir = &Fake_GetSubPluginDir;
        fakeHost.Log             = &Fake_Log;
        fakeHost.ChatPrint       = &Fake_ChatPrint;
        fakeHost.ChatPrintf      = &Fake_ChatPrintf;
        fakeHost.ChatPrintAsync  = &Fake_ChatPrintAsync;
        fakeHost.ChatPrintfAsync = &Fake_ChatPrintfAsync;
        fakeHost.SetEngineMode   = &Fake_SetEngineMode;
        fakeHost.GetEngineMode   = &Fake_GetEngineMode;
        fakeHost.ResetEpoch      = &Fake_ResetEpoch;
        fakeHost.GetMasterSeed   = &Fake_GetMasterSeed;
        fakeHost.ExecuteCommand  = &Fake_ExecuteCommand;

        auto& eng = tas::TasEngine::Instance();
        EXPECT(eng.Init(&fakeHost, 1U), "Test 35: TasEngine::Init failed");
        std::uint64_t tickSeq = 1ULL;
        eng.OnHostMainThreadTick(tickSeq);

        const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
        std::atomic<bool> done{ false };
        int failStep = 0;
        std::string failErr;

        std::thread cliThr([&]() {
            struct Guard { std::atomic<bool>& f; ~Guard() { f.store(true, std::memory_order_release); } } g{ done };
            studio::StudioIpcClient cli;
            if (!cli.Connect(pid)) { failStep = 1; failErr = cli.LastError(); return; }

            // P0-2: reload/unload over IPC must be rejected cleanly
            if (cli.ExecMiraCmd("reload tas") || cli.ExecMiraCmd("$rng unload tas")) {
                failStep = 2; failErr = "reload/unload should have been rejected"; return;
            }
            // P2-2: sparse startFrame > frames_.size() must be rejected
            tas::TasFrame f{};
            if (cli.SetFramesRange(50000U, &f, 1U)) {
                failStep = 3; failErr = "sparse SetFramesRange should have been rejected"; return;
            }
            // P2-2: NaN stick values in SetLatch must be sanitized to finite 0.0f
            tas::TasShmLatchPod badPod{};
            badPod.armed          = 1U;
            badPod.holdPadButtons = 0xFFFF0000U | tas::kPadBitY;
            badPod.hasStick       = 1U;
            badPod.lx             = std::numeric_limits<float>::quiet_NaN();
            badPod.ly             = 99.0f;
            if (!cli.SetLatch(badPod)) { failStep = 4; failErr = cli.LastError(); return; }
            ::Sleep(25U);
            tas::TasShmBody shm{};
            if (!cli.PollShm(shm) || shm.latch.holdPadButtons != tas::kPadBitY ||
                !std::isfinite(shm.latch.lx) || shm.latch.lx != 0.0f || shm.latch.ly != 1.0f) {
                failStep = 5; failErr = "SetLatch sanitization failed"; return;
            }
            // P1-2 (#193): EditSetFramesRange marks kShmFlagHasUnsavedEdits (NOT kShmFlagHasUnsavedRec)
            // so Studio highlights Save* without popping up `Abort Rec` or auto-saving on Shutdown.
            if (!cli.SetFramesRange(0U, &f, 1U)) { failStep = 6; failErr = cli.LastError(); return; }
            ::Sleep(25U);
            if (!cli.PollShm(shm) ||
                (shm.flags & tas::kShmFlagHasUnsavedEdits) == 0U ||
                (shm.flags & tas::kShmFlagHasUnsavedRec) != 0U) {
                failStep = 7; failErr = "Unsaved edits flag split mismatch in SHM"; return;
            }
            cli.Disconnect();
        });

        const std::uint64_t t0 = ::GetTickCount64();
        while (!done.load(std::memory_order_acquire) && (::GetTickCount64() - t0) < 4000ULL) {
            eng.OnHostMainThreadTick(++tickSeq);
            ::Sleep(2U);
        }
        cliThr.join();
        eng.Shutdown();
        ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
        EXPECT(failStep == 0, "Test 35: IPC hardening failed at step %d (%s)", failStep, failErr.c_str());
    }

    // 4. Restart F0 (`PostRestartAction::Pause` with loaded tape) -> `+N` Step executes tape inputs & stops at tape end
    {
        constexpr std::size_t kFakeImageSize = 0x05200000U;
        auto* fakeExe = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "Test 35(4): VirtualAlloc reserve failed");
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeImageSize;

        struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub kStubs[tas::addr::kHookCount] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } },
        { 1U, { 0xC3 } }, { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
        { 1U, { 0xC3 } }, { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } }
        };
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
                   "Test 35(4): commit hook page %zu failed", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            if (i == 0U) {
                auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
                tail[0] = 0xFFU; tail[1] = 0x25U; std::memset(tail + 2U, 0, 4U);
                const std::uint64_t bodyAddr = reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15);
                std::memcpy(tail + 6U, &bodyAddr, 8U);
            } else {
                std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
            }
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
        }

        const std::uint32_t sPages[] = { 0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U };
        for (std::uint32_t pg : sPages) {
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
                   "Test 35(4): commit singleton page 0x%X failed", pg);
        }
        std::vector<std::uint8_t> mhMainBuf(0xB1000U, 0U), padBuf(0x2000U, 0U), cmdBuf(0x1000U, 0U),
                                  plBuf(0x15000U, 0U), sPlBuf(0xB000U, 0U), sQuestBuf(0x14000U, 0U),
                                  camSysBuf(0x200U, 0U), camUnitBuf(0x2000U, 0U);
        const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(mhMainBuf.data());
        const auto padPtr     = reinterpret_cast<std::uintptr_t>(padBuf.data());
        const auto cmdPtr     = reinterpret_cast<std::uintptr_t>(cmdBuf.data());
        const auto plPtr      = reinterpret_cast<std::uintptr_t>(plBuf.data());
        const auto sPlPtr     = reinterpret_cast<std::uintptr_t>(sPlBuf.data());
        const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(sQuestBuf.data());
        const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(camSysBuf.data());
        const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(camUnitBuf.data());

        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;
        *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
        *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
        *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
        *reinterpret_cast<std::uint32_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
        *reinterpret_cast<std::uintptr_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
        *reinterpret_cast<std::uintptr_t*>(cmdPtr + tas::addr::kOffCmdCtrlOwner)       = plPtr;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

        g_mockBiq = MockBetterInqState{};
        g_mockBiq.status.ready = 1U; g_mockBiq.status.enabled = 1U;
        g_mockBiq.status.characterLinked = 1U; g_mockBiq.status.startupReady = 1U;
        g_mockBiq.cmdState = BETTERINQ_CMD_COMPLETED; g_mockBiq.cmdResult = BETTERINQ_OK;
        g_mockBiq.setStage1OnReq = true;
        BetterINQ_ApiV1 mockBiqApi{};
        mockBiqApi.structSize       = sizeof(BetterINQ_ApiV1);
        mockBiqApi.version          = BETTERINQ_API_VERSION_1;
        mockBiqApi.Release          = &MockBiq_Release;
        mockBiqApi.GetStatus        = &MockBiq_GetStatus;
        mockBiqApi.RequestRestart   = &MockBiq_RequestRestart;
        mockBiqApi.GetCommandStatus = &MockBiq_GetCommandStatus;

        MhwRngHostApi fakeHost{};
        fakeHost.apiVersion      = kMhwRngApiVersion;
        fakeHost.structSize      = sizeof(MhwRngHostApi);
        fakeHost.exeBase         = exeBase;
        fakeHost.exeEnd          = exeEnd;
        fakeHost.GetSubPluginDir = &Fake_GetSubPluginDir;
        fakeHost.Log             = &Fake_Log;
        fakeHost.ChatPrint       = &Fake_ChatPrint;
        fakeHost.ChatPrintf      = &Fake_ChatPrintf;
        fakeHost.ChatPrintAsync  = &Fake_ChatPrintAsync;
        fakeHost.ChatPrintfAsync = &Fake_ChatPrintfAsync;
        fakeHost.SetEngineMode   = &Fake_SetEngineMode;
        fakeHost.GetEngineMode   = &Fake_GetEngineMode;
        fakeHost.ResetEpoch      = &Fake_ResetEpoch;
        fakeHost.GetMasterSeed   = &Fake_GetMasterSeed;
        fakeHost.ExecuteCommand  = &Fake_ExecuteCommand;

        auto& eng = tas::TasEngine::Instance();
        EXPECT(eng.Init(&fakeHost, 1U), "Test 35(4): Init failed");
        eng.AttachCustomBetterInqForTest(mockBiqApi, 77ULL);

        // Populate 2-frame tape in memory (`F0=Y`, `F1=B`)
        tas::TasFrame two[2]{};
        two[0].pad[0].on = tas::kPadBitY; two[0].flags = tas::kTasFrameFlagHasPad0;
        two[1].pad[0].on = tas::kPadBitB; two[1].flags = tas::kTasFrameFlagHasPad0;
        EXPECT(eng.EditSetFramesRange(0U, two, 2U), "Test 35(4): EditSetFramesRange failed");

        using TickFn = void(__fastcall*)(std::uintptr_t);
        const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callPad  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
        const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

        // Trigger `Restart F0` (`PostRestartAction::Pause`) and complete reload -> Frame-0 latch
        EXPECT(eng.RequestRestart(66845U, tas::PostRestartAction::Pause), "Test 35(4): RequestRestart failed");
        callMain(mhMainPtr); // IssueRequest
        g_mockBiq.status.loading = 1U; *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMain(mhMainPtr); // WaitingLeave -> WaitingControl
        g_mockBiq.status.loading = 0U; g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmd(cmdPtr);
        callMain(mhMainPtr); // Frame-0 latch -> PAUSED @ F0 with pausedFromPlaying_=true!
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused && eng.CurrentFrame() == 0U,
               "Test 35(4): expected PAUSED @ F0 after Restart F0");

        // Click `+5F` -> MUST inject F0 (`kPadBitY`), then F1 (`kPadBitB`), then auto-pause at F2 (0 overshoot)!
        EXPECT(eng.StepFrames(5U), "Test 35(4): StepFrames(5) failed");
        auto readPad0On = [&]() -> std::uint32_t {
            return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn);
        };
        callMain(mhMainPtr); callPad(padPtr);
        EXPECT(readPad0On() == tas::kPadBitY && eng.CurrentFrame() == 1U,
               "Test 35(4): Step #1 after Restart F0 did not inject F0=Y (pad0=0x%X curF=%u)",
               readPad0On(), eng.CurrentFrame());
        callMain(mhMainPtr); callPad(padPtr);
        EXPECT(readPad0On() == tas::kPadBitB && eng.CurrentFrame() == 2U,
               "Test 35(4): Step #2 after Restart F0 did not inject F1=B (pad0=0x%X curF=%u)",
               readPad0On(), eng.CurrentFrame());
        // 3rd tick must auto-pause at tape end (`idleFlag == 1`, no extra step past F2!)
        callMain(mhMainPtr);
        EXPECT(*reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPausedIdleFrame) == 1U &&
               eng.CurrentFrame() == 2U,
               "Test 35(4): Step past tape end did not auto-pause cleanly at F2");

        eng.Shutdown();
        ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
    }

    std::printf("[PASS] Phase 1 Code Review Hardening Regressions verified (P0-1/P0-2/P1-2/P2-1/P2-2/RestartF0-Step)!\n");
    return true;
}
