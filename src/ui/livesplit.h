// Asynchronous one-way client for a local LiveSplit Server named pipe (\\.\pipe\LiveSplit).
// No network sockets or ports. Uses a lock-free single-producer, single-consumer atomic ring:
// never waits or spins on the game thread, drops only setgametime when full, and stays silent
// when LiveSplit is not running.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>

namespace ub::splits {

// Shutdown contract: call Stop() from the game thread when the game closes, never from DllMain.
// Static destructors run after Windows has ended background threads, so ~LiveSplitClient takes
// no lock and never waits.
class LiveSplitClient {
public:
    static constexpr size_t kQueueCapacity = 64;
    static constexpr uint32_t kSetGameTimeLimit = 32; // reserves half the ring for critical commands
    static constexpr const wchar_t* kDefaultPipe = L"\\\\.\\pipe\\LiveSplit";
    static_assert((kQueueCapacity & (kQueueCapacity - 1)) == 0, "SPSC ring capacity must be a power of two");

    explicit LiveSplitClient(const wchar_t* pipeName = kDefaultPipe) {
        SetPipeName(pipeName);
    }

    ~LiveSplitClient() noexcept {
        stop_.store(true, std::memory_order_release);
    }

    LiveSplitClient(const LiveSplitClient&) = delete;
    LiveSplitClient& operator=(const LiveSplitClient&) = delete;

    // Only local named pipes on this PC (\\.\pipe\...) are accepted. Call before starting a run.
    bool SetPipeName(const wchar_t* pipeName) {
        if (started_.load(std::memory_order_acquire)) return false;
        if (!pipeName || wcsncmp(pipeName, L"\\\\.\\pipe\\", 9) != 0 || pipeName[9] == 0) {
            pipeName_ = kDefaultPipe;
            return false;
        }
        pipeName_ = pipeName;
        return true;
    }

    void SetEnabled(bool enabled) noexcept {
        enabled_.store(enabled, std::memory_order_release);
        if (!enabled && started_.load(std::memory_order_acquire)) Enqueue(Op::Disconnect, 0);
    }

    bool IsEnabled() const noexcept {
        return enabled_.load(std::memory_order_acquire);
    }

    bool IsConnected() const noexcept {
        return connected_.load(std::memory_order_acquire);
    }

    // Single-producer game-thread commands (lock-free, never blocks).
    bool StartTimer() noexcept { return EnqueueIfEnabled(Op::StartTimer, 0); }
    bool Split() noexcept { return EnqueueIfEnabled(Op::Split, 0); }
    bool SkipSplit() noexcept { return EnqueueIfEnabled(Op::SkipSplit, 0); }
    bool Reset() noexcept { return EnqueueIfEnabled(Op::Reset, 0); }
    bool InitGameTime() noexcept { return EnqueueIfEnabled(Op::InitGameTime, 0); }
    bool SetGameTime(int64_t us) noexcept { return EnqueueIfEnabled(Op::SetGameTime, us < 0 ? 0 : us); }
    bool PauseGameTime() noexcept { return EnqueueIfEnabled(Op::PauseGameTime, 0); }
    bool UnpauseGameTime() noexcept { return EnqueueIfEnabled(Op::UnpauseGameTime, 0); }

    void BeginRun(bool resetFirst = true) noexcept {
        if (!IsEnabled()) return;
        if (resetFirst) Reset();
        StartTimer();
        InitGameTime();
        SetGameTime(0);
    }

    static std::string FormatTimeSpan(int64_t us) {
        if (us < 0) us = 0;
        const int64_t frac = us % 1000000LL;
        const int64_t totalSec = us / 1000000LL;
        const int sec = static_cast<int>(totalSec % 60LL);
        const int64_t totalMin = totalSec / 60LL;
        const int min = static_cast<int>(totalMin % 60LL);
        const int64_t hours = totalMin / 60LL;
        char buf[64];
        std::snprintf(buf, sizeof buf, "%02lld:%02d:%02d.%06lld",
                      static_cast<long long>(hours), min, sec, static_cast<long long>(frac));
        return buf;
    }

    void FlushForTest(DWORD timeoutMs = 1000) noexcept {
        const ULONGLONG deadline = GetTickCount64() + timeoutMs;
        while (GetTickCount64() < deadline) {
            const uint32_t r = read_.load(std::memory_order_acquire);
            const uint32_t w = write_.load(std::memory_order_acquire);
            if (r == w && !workerBusy_.load(std::memory_order_acquire)) return;
            Sleep(1);
        }
    }

    // Call from the game thread on normal game close (never from DllMain).
    bool Stop(DWORD limitMs = 200) noexcept {
        stop_.store(true, std::memory_order_release);
        HANDLE thread = thread_.load(std::memory_order_acquire);
        if (stopEvent_) SetEvent(stopEvent_);
        if (wake_) SetEvent(wake_);
        // A timed-out worker still owns its handles. A later Stop can join it.
        if (thread && WaitForSingleObject(thread, limitMs) != WAIT_OBJECT_0) return false;
        if (thread) CloseHandle(thread);
        thread_.store(nullptr, std::memory_order_release);
        ClosePipe();
        if (writeEvent_) { CloseHandle(writeEvent_); writeEvent_ = nullptr; }
        if (stopEvent_) { CloseHandle(stopEvent_); stopEvent_ = nullptr; }
        if (wake_) { CloseHandle(wake_); wake_ = nullptr; }
        read_.store(0);
        write_.store(0);
        started_.store(false, std::memory_order_release);
        stop_.store(false, std::memory_order_release);
        return true;
    }

private:
    enum class Op : uint8_t {
        StartTimer,
        Split,
        SkipSplit,
        Reset,
        InitGameTime,
        SetGameTime,
        PauseGameTime,
        UnpauseGameTime,
        Disconnect
    };

    struct Item {
        Op op{Op::StartTimer};
        int64_t us{};
    };

    bool EnqueueIfEnabled(Op op, int64_t us) noexcept {
        if (!enabled_.load(std::memory_order_acquire)) return false;
        return Enqueue(op, us);
    }

    // Wait-free single-producer enqueue. Drops SetGameTime once kSetGameTimeLimit slots are in
    // flight so critical commands (StartTimer, Split, SkipSplit, Reset, pause/unpause) always fit.
    bool Enqueue(Op op, int64_t us) noexcept {
        if (stop_.load(std::memory_order_acquire)) return false;
        if (!EnsureThread()) return false;

        const uint32_t w = write_.load(std::memory_order_relaxed);
        const uint32_t r = read_.load(std::memory_order_acquire);
        const uint32_t used = w - r;
        const uint32_t limit = (op == Op::SetGameTime)
            ? kSetGameTimeLimit
            : static_cast<uint32_t>(kQueueCapacity);
        if (used >= limit) return false;

        ring_[w & (kQueueCapacity - 1)] = Item{op, us};
        write_.store(w + 1, std::memory_order_release);
        SetEvent(wake_);
        return true;
    }

    bool EnsureThread() noexcept {
        if (started_.load(std::memory_order_acquire)) return true;
        if (!wake_) wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!stopEvent_) stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        else ResetEvent(stopEvent_);
        if (!writeEvent_) writeEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!wake_ || !stopEvent_ || !writeEvent_) return false;

        HANDLE th = CreateThread(nullptr, 0, &LiveSplitClient::ThreadProc, this, 0, nullptr);
        if (!th) return false;
        thread_.store(th, std::memory_order_release);
        started_.store(true, std::memory_order_release);
        return true;
    }

    static DWORD WINAPI ThreadProc(void* param) noexcept {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        static_cast<LiveSplitClient*>(param)->WorkerLoop();
        return 0;
    }

    void WorkerLoop() noexcept {
        for (;;) {
            const uint32_t r = read_.load(std::memory_order_relaxed);
            const uint32_t w = write_.load(std::memory_order_acquire);
            if (r != w) {
                workerBusy_.store(true, std::memory_order_release);
                const Item item = ring_[r & (kQueueCapacity - 1)];
                read_.store(r + 1, std::memory_order_release);
                if (stop_.load(std::memory_order_acquire)) {
                    workerBusy_.store(false, std::memory_order_release);
                    ClosePipe();
                    return;
                }
                Process(item);
                continue;
            }

            workerBusy_.store(false, std::memory_order_release);
            if (stop_.load(std::memory_order_acquire)) {
                ClosePipe();
                return;
            }
            HANDLE waits[2]{wake_, stopEvent_};
            WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        }
    }

    void Process(const Item& item) noexcept {
        if (item.op == Op::Disconnect) {
            ClosePipe();
            return;
        }

        if (pipe_ == INVALID_HANDLE_VALUE) {
            if (item.op != Op::StartTimer && item.op != Op::Reset) return;
            TryConnect();
            if (pipe_ == INVALID_HANDLE_VALUE) return;
        }

        char line[96];
        int len = 0;
        switch (item.op) {
        case Op::StartTimer:      len = std::snprintf(line, sizeof line, "starttimer\r\n"); break;
        case Op::Split:           len = std::snprintf(line, sizeof line, "split\r\n"); break;
        case Op::SkipSplit:       len = std::snprintf(line, sizeof line, "skipsplit\r\n"); break;
        case Op::Reset:           len = std::snprintf(line, sizeof line, "reset\r\n"); break;
        case Op::InitGameTime:    len = std::snprintf(line, sizeof line, "initgametime\r\n"); break;
        case Op::PauseGameTime:   len = std::snprintf(line, sizeof line, "pausegametime\r\n"); break;
        case Op::UnpauseGameTime: len = std::snprintf(line, sizeof line, "unpausegametime\r\n"); break;
        case Op::SetGameTime: {
            const std::string ts = FormatTimeSpan(item.us);
            len = std::snprintf(line, sizeof line, "setgametime %s\r\n", ts.c_str());
            break;
        }
        case Op::Disconnect: return;
        }
        if (len <= 0) return;

        if (!WriteLine(line, static_cast<DWORD>(len))) {
            ClosePipe();
        }
    }

    void TryConnect() noexcept {
        HANDLE h = CreateFileW(pipeName_.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                               FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            connected_.store(false, std::memory_order_release);
            return;
        }
        pipe_ = h;
        connected_.store(true, std::memory_order_release);
    }

    bool WriteLine(const char* data, DWORD len) noexcept {
        if (pipe_ == INVALID_HANDLE_VALUE || !writeEvent_) return false;
        ResetEvent(writeEvent_);
        OVERLAPPED ov{};
        ov.hEvent = writeEvent_;
        DWORD written = 0;
        if (WriteFile(pipe_, data, len, &written, &ov)) {
            return written == len;
        }
        if (GetLastError() != ERROR_IO_PENDING) return false;
        HANDLE waits[2]{writeEvent_, stopEvent_};
        const DWORD res = WaitForMultipleObjects(stopEvent_ ? 2 : 1, waits, FALSE, 120);
        if (res != WAIT_OBJECT_0) {
            CancelIo(pipe_);
            GetOverlappedResult(pipe_, &ov, &written, TRUE);
            return false;
        }
        return GetOverlappedResult(pipe_, &ov, &written, FALSE) && written == len;
    }

    void ClosePipe() noexcept {
        if (pipe_ != INVALID_HANDLE_VALUE) {
            CloseHandle(pipe_);
            pipe_ = INVALID_HANDLE_VALUE;
        }
        connected_.store(false, std::memory_order_release);
    }

    std::wstring pipeName_{kDefaultPipe};
    std::atomic<bool> enabled_{true};
    std::atomic<bool> connected_{false};
    std::atomic<bool> started_{false};
    std::atomic<bool> stop_{false};
    std::atomic<bool> workerBusy_{false};
    std::atomic<uint32_t> write_{0};
    std::array<Item, kQueueCapacity> ring_{};
    std::atomic<uint32_t> read_{0};
    HANDLE wake_{};
    HANDLE stopEvent_{};
    HANDLE writeEvent_{};
    std::atomic<HANDLE> thread_{nullptr};
    HANDLE pipe_{INVALID_HANDLE_VALUE};
};

} // namespace ub::splits
