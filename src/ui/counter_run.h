// Test flights only. One producer (Present), one writer, no locks or file calls on Present.
#pragma once
#include "../core/paths.h"
#include <charconv>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <new>

namespace panel {
struct FlightRow { double at; float game; unsigned steps; int pieces; };
constexpr char Header[] = "at,game,steps,pieces\n";

struct Recorder {
    // Publish even the unfinished block so stopping on a paused picture loses no tail.
    struct Block {
        FlightRow rows[256];
        std::atomic<unsigned> count{};
        std::atomic<Block*> next{};
    };
    Block *head = new(std::nothrow) Block, *tail = head;
    HANDLE wake = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    std::atomic<bool> failed{};
    ub::paths::Path path;
    float lastWake = 0;

    void Put(FlightRow row) {
        if (failed.load(std::memory_order_relaxed)) return;
        unsigned n = tail->count.load(std::memory_order_relaxed);
        if (n == std::size(tail->rows)) {
            auto* block = new(std::nothrow) Block;
            if (!block) { failed = true; ub::Log("counter: not enough memory for recording"); return; }
            tail->next.store(block, std::memory_order_release);
            tail = block;
            n = 0;
        }
        tail->rows[n] = row;
        tail->count.store(n + 1, std::memory_order_release);
        if (row.game < lastWake || row.game - lastWake >= .25f) {
            lastWake = row.game;
            SetEvent(wake);
        }
    }

    static DWORD WINAPI Write(void* arg) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
        auto& log = *static_cast<Recorder*>(arg);
        FILE* out = _wfopen(log.path, L"w");
        if (!out) { log.failed = true; ub::Log("counter: cannot write %s", ub::paths::Utf8(log.path).text); return 1; }
        fputs(Header, out);
        Block*& head = log.head;
        unsigned i = 0;
        for (;;) {
            unsigned n = head->count.load(std::memory_order_acquire);
            for (; i < n; ++i) {
                // Shortest round-trip times, regardless of locale. Rounding can move a refresh by a frame.
                const FlightRow& r = head->rows[i];
                char line[128];
                auto p = std::to_chars(line, line + sizeof line, r.at).ptr;
                *p++ = ',';
                p = std::to_chars(p, line + sizeof line, r.game).ptr;
                *p = 0;
                fprintf(out, "%s,%u,%d\n", line, r.steps, r.pieces);
            }
            if (fflush(out) || ferror(out)) {
                log.failed = true;
                ub::Log("counter: write failed for %s", ub::paths::Utf8(log.path).text);
                fclose(out);
                return 1;
            }
            if (n == std::size(head->rows)) {
                if (Block* next = head->next.load(std::memory_order_acquire)) {
                    delete head;
                    head = next;
                    i = 0;
                    continue;
                }
            }
            WaitForSingleObject(log.wake, 32);
        }
    }
    static Recorder* Open(const char* path) {
        auto* log = new(std::nothrow) Recorder;
        if (!log) { ub::Log("counter: not enough memory for recorder"); return nullptr; }
        ub::paths::Path requested;
        const bool fits = ub::paths::Wide(requested, path) && ub::paths::Full(log->path, requested);
        HANDLE thread = fits && log->head && log->wake ? CreateThread(nullptr, 0, Write, log, 0, nullptr) : nullptr;
        if (thread) { CloseHandle(thread); return log; }
        if (log->wake) CloseHandle(log->wake);
        delete log->head;
        delete log;
        ub::Log("counter: cannot start writer for %s", path);
        return nullptr;
    }
};
} // namespace panel
