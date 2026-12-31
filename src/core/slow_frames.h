#pragma once
#include <atomic>
#include <cstdint>
#include <intrin.h>
#include <windows.h>

namespace ub::slow {
// One writer per clock. For a dump, read backwards from (next - 1) until
// the intervals cover a minute. 512 KiB per clock, over 60 s at 2000 fps.
// A faster burst can overwrite older entries, never hold up the next frame.
struct History {
    static constexpr unsigned capacity = 1 << 17;
    float ms[capacity];
    unsigned next{};
    double last{};
    float Sample(double now) {
        const float elapsed = last && now > last ? float((now - last) * 1000) : 0;
        last = now;
        if (elapsed) ms[next++ % capacity] = elapsed;
        return elapsed;
    }
};

// Milliseconds spent between successive game ticks. engine includes
// physics, physics includes its main wait. Worker and render times overlap.
struct Costs {
    float engine{}, physics{}, mainWait{}, finishEffects{}, dilation{};
    float limit{}, late{}, input{}, renderWait{-1}, gpuWait{-1}, gpuQueue{-1}, driverPresent{-1};
    float flush{-1}, acquireFront{-1}, antiLag{-1}, marker{-1}, release{-1}, acquire{-1}, submit{-1};
    float submitIdle{-1}, queueIdle{-1};
    int presents{-1};
    int skipped{}, kept{};
};

// Only static names are published. On each thread a nested call restores its
// caller, including a window message dispatched inside an engine wait.
using Step = std::atomic<const char*>;
struct Scope {
    Step& slot;
    const char* previous;
    Scope(Step& state, const char* name) : slot(state), previous(slot.load(std::memory_order_relaxed)) {
        slot.store(name, std::memory_order_relaxed);
    }
    ~Scope() { slot.store(previous, std::memory_order_relaxed); }
};

inline const char* MessageName(unsigned msg) {
    switch (msg) {
    case WM_ACTIVATE: return "WM_ACTIVATE";
    case WM_ACTIVATEAPP: return "WM_ACTIVATEAPP";
    case WM_SETFOCUS: return "WM_SETFOCUS";
    case WM_KILLFOCUS: return "WM_KILLFOCUS";
    case WM_DISPLAYCHANGE: return "WM_DISPLAYCHANGE";
    case WM_SETTINGCHANGE: return "WM_SETTINGCHANGE";
    case WM_DEVICECHANGE: return "WM_DEVICECHANGE";
    case WM_INPUT_DEVICE_CHANGE: return "WM_INPUT_DEVICE_CHANGE";
    case WM_POWERBROADCAST: return "WM_POWERBROADCAST";
    case WM_CAPTURECHANGED: return "WM_CAPTURECHANGED";
    case WM_SIZE: return "WM_SIZE";
    case WM_WINDOWPOSCHANGED: return "WM_WINDOWPOSCHANGED";
    case WM_ENTERSIZEMOVE: return "WM_ENTERSIZEMOVE";
    case WM_EXITSIZEMOVE: return "WM_EXITSIZEMOVE";
    default: return nullptr;
    }
}

struct Window {
    std::atomic<HWND> game{};
    std::atomic<unsigned> messages{};  // high half is the running count, low half the last message
    bool Front() const {
        const HWND w = GetForegroundWindow();
        if (auto target = game.load(std::memory_order_relaxed)) return w == target;
        DWORD pid = 0;
        return w && GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId();
    }
    void Note(unsigned msg) {
        const unsigned prior = messages.load(std::memory_order_relaxed);
        messages.store(((prior + 65536) & 0xffff0000) | msg, std::memory_order_relaxed);
    }
};

struct Interval {
    unsigned start{};
    float ms{}, gameCpu{-1}, renderCpu{-1};
    bool frontFrom{}, frontTo{};
    unsigned count{}, message{}, peerLead{};
};
inline unsigned Stamp(double seconds) { return unsigned(uint64_t(seconds * 1000)); }

// Estimate running time using the TSC over this interval. Unavailable on
// the first sample or a thread swap. The other thread's baseline can be
// slightly older, as indicated by peerLead (whole milliseconds).
struct Cycles {
    ULONG64 tsc{}, self{}, other{};
    static float Ms(ULONG64 a, ULONG64 b, ULONG64 ticks, float wall) {
        return a && b >= a && ticks ? wall * float(double(b - a) / double(ticks)) : -1;
    }
    void Finish(const Cycles& end, Interval& span, bool render) const {
        if (!tsc || end.tsc <= tsc) return;
        const auto ticks = end.tsc - tsc;
        (render ? span.renderCpu : span.gameCpu) = Ms(self, end.self, ticks, span.ms);
        (render ? span.gameCpu : span.renderCpu) = Ms(other, end.other, ticks, span.ms);
    }
};

// Each clock owns its previous readings. Pass a query-only handle to the
// other clock once per thread lifetime. Only the recipient uses or retires it.
struct Clock {
    std::atomic<ULONG64> cycles{};
    std::atomic<unsigned> began{};
    std::atomic<HANDLE> incoming{};
    std::atomic<DWORD> id{};
    HANDLE peer{};
    Cycles prior{};
    bool front{};
    unsigned messages{}, lead{};
    Interval Sample(Clock& opposite, const Window& window, double now, float ms, bool render) {
        if (id.load(std::memory_order_relaxed) != GetCurrentThreadId()) {
            id.store(GetCurrentThreadId(), std::memory_order_relaxed);
            HANDLE handle = nullptr;
            DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &handle,
                            THREAD_QUERY_LIMITED_INFORMATION, FALSE, 0);
            if (auto stale = opposite.incoming.exchange(handle)) CloseHandle(stale);
            prior = {};
        }
        if (incoming.load(std::memory_order_acquire)) {
            if (peer) CloseHandle(peer);
            peer = incoming.exchange(nullptr);
            prior.other = 0;
        }
        Cycles end{__rdtsc()};
        QueryThreadCycleTime(GetCurrentThread(), &end.self);
        // Querying the opposite thread can be more expensive than querying
        // ourselves. Reuse a recent reading on fast frames only. Always
        // get both end readings directly for a possible report.
        const unsigned stamp = Stamp(now);
        unsigned age = stamp - opposite.began.load(std::memory_order_acquire);
        if (peer) {
            if (ms <= 25 && age < 4) end.other = opposite.cycles.load(std::memory_order_relaxed);
            else {
                QueryThreadCycleTime(peer, &end.other);
                age = 0;
            }
        }
        const unsigned value = window.messages.load(std::memory_order_relaxed);
        const bool active = window.Front();
        Interval span{began.load(std::memory_order_relaxed), ms};
        cycles.store(end.self, std::memory_order_relaxed);
        began.store(stamp, std::memory_order_release);
        if (ms > 25) {
            prior.Finish(end, span, render);
            if (prior.other) span.peerLead = lead;
            span.frontFrom = front;
            span.frontTo = active;
            span.count = ((value >> 16) - (messages >> 16)) & 65535;
            if (span.count) span.message = value & 65535;
        }
        prior = end;
        lead = age;
        front = active;
        messages = value;
        return span;
    }
};
struct Watch {
    Step game{"game loop"};
    Clock ticks;
    Window window;
    Step render{"render loop"};
    Clock pictures;
    std::atomic<unsigned> eventUs{};
    Step* Here() {
        const DWORD id = GetCurrentThreadId();
        if (ticks.id.load(std::memory_order_relaxed) == id) return &game;
        if (pictures.id.load(std::memory_order_relaxed) == id) return &render;
        return nullptr;
    }
};

// One producer, one reader. A later short picture cannot erase a slow gap.
struct PresentTimes {
    std::atomic<unsigned> totalUs{};
    Interval gap{};
    std::atomic<bool> pending{};
    void Begin(const Interval& span) {
        if (span.ms <= 25 || pending.load(std::memory_order_acquire)) return;
        gap = span;
        pending.store(true, std::memory_order_release);
    }
    void End(unsigned us) {
        totalUs.store(totalUs.load(std::memory_order_relaxed) + us, std::memory_order_relaxed);
    }
    Interval TakeGap() {
        if (!pending.load(std::memory_order_acquire)) return {};
        const Interval read = gap;
        pending.store(false, std::memory_order_release);
        return read;
    }
};
static_assert(std::atomic<ULONG64>::is_always_lock_free && Step::is_always_lock_free && std::atomic<HANDLE>::is_always_lock_free &&
              std::atomic<bool>::is_always_lock_free && std::atomic<unsigned>::is_always_lock_free);
inline float Since(const std::atomic<unsigned>& us, unsigned& previous) {
    const unsigned now = us.load(std::memory_order_relaxed), delta = now - previous;
    previous = now;
    return delta * .001f;
}
struct Level {
    const void* info{};
    float age{}, dilation{};
    const void* pawn{};
    bool menu{}, paused{};
};
struct Filter {
    static constexpr unsigned maxLines = 200;
    Level prior{};
    double last{};
    unsigned lines{};
    bool Accept(double now, float frame, float gap, Level current) {
        const Level start = prior;
        prior = current;
        if (!(frame > 25 || gap > 25) || lines >= maxLines) return false;
        if (!current.info || start.info != current.info || current.age < start.age) return false;
        if (frame <= 150 && gap <= 150) {
            if (start.menu || current.menu || start.paused || current.paused || start.age < 5 ||
                start.pawn != current.pawn || (lines && now - last < 1)) return false;
        }
        ++lines;
        last = now;
        return true;
    }
};
}
