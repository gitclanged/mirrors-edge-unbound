// The log lines on their way to disk. Whoever logs only copies the line into memory; one thread writes it out.
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace ub {
struct LogQueue {
    static constexpr uint32_t kSize = 1 << 18;               // power of two, about 2500 lines
    char ring[kSize];
    std::atomic<uint32_t> head{ 0 }, tail{ 0 };              // bytes ever queued, bytes ever written
    HANDLE file = INVALID_HANDLE_VALUE, wake = nullptr;
    uint64_t start = 0;                                      // file size when the queue took over
    uint32_t lost = 0;

    // One caller at a time (the log's lock). Waits for the disk only if the queue is full, once and not for long. After that lines are dropped
    // until there is room again, and the log says how many.
    void Put(const char* s, uint32_t n) {
        char note[48]; uint32_t extra = lost ? (uint32_t)sprintf_s(note, "(%u lines lost)\r\n", lost) : 0;
        for (int i = 0; Room() < n + extra; ++i) { if (lost || i == 50) { ++lost; return; } SetEvent(wake); Sleep(1); }
        if (extra) { Copy(note, extra); lost = 0; }
        Copy(s, n);
        SetEvent(wake);
    }
    uint32_t Room() const { return kSize - (head.load(std::memory_order_relaxed) - tail.load(std::memory_order_acquire)); }
    void Copy(const char* s, uint32_t n) {
        uint32_t h = head.load(std::memory_order_relaxed), at = h & (kSize - 1), first = n < kSize - at ? n : kSize - at;
        memcpy(ring + at, s, first); memcpy(ring, s + first, n - first);
        head.store(h + n, std::memory_order_release);
    }
    // Until everything is on disk, at most this long. For the last words of a crashing game.
    void Wait(int ms) { for (; ms > 0 && tail.load(std::memory_order_acquire) != head.load(std::memory_order_relaxed); --ms) { SetEvent(wake); Sleep(1); } }
    // One caller at a time (the writer, or the end of the process once the writer is gone). Takes no lock, so a writer that is not running
    // never holds up the game. Writing at a fixed place makes it harmless to write a piece again after the writer was stopped halfway.
    void Drain() {
        for (;;) {
            uint32_t t = tail.load(std::memory_order_relaxed), n = head.load(std::memory_order_acquire) - t, at = t & (kSize - 1);
            if (!n) return;
            if (n > kSize - at) n = kSize - at;
            uint64_t place = start + t; OVERLAPPED o{}; o.Offset = (DWORD)place; o.OffsetHigh = (DWORD)(place >> 32); DWORD w;
            WriteFile(file, ring + at, n, &w, &o);
            tail.store(t + n, std::memory_order_release);
        }
    }
};
} // namespace ub
