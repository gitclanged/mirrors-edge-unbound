// Glass and other PhysX particles hit the level on several cores instead of one.
//
// PhysXCore.dll 2.8.0 moves a particle system in stages on one thread. By far the most expensive one tests every particle
// against the shapes near it: a shard against the level costs tens of microseconds, a burst of glass 90 ms per step. That stage walks over packets of
// particles and calls one function per packet, and that function writes to nothing but its own particles. So the stage runs as it is, its calls are only
// written down, and when it is through the work is done by several threads, cut into ranges of particles. Every particle still meets its shapes in the
// original order, so the result is the same.
//
// The places and the idea come from UnhobbleX (https://github.com/villevu/UnhobbleX, MIT, see CREDITS.md). If it is installed, this module does nothing.
#include "../core/core.h"
#include "../core/paths.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <vector>
#include <intrin.h>

namespace cores {
// One line of a packet's list: `count` particles from `first` on against one shape.
#pragma pack(push, 1)
struct Record { uint32_t shape; uint16_t other, count, first; };
#pragma pack(pop)
static_assert(sizeof(Record) == 10);

struct Span { unsigned units, lo, hi; };
Span Measure(const Record* b, const Record* e) {
    Span s{ 0, ~0u, 0 };
    for (; b < e; ++b) if (b->count) { s.units += b->count; s.lo = std::min<unsigned>(s.lo, b->first); s.hi = std::max<unsigned>(s.hi, b->first + b->count); }
    return s;
}
// The part of a list that belongs to the particles from..to-1. Returns the end of the copy.
Record* Cut(const Record* b, const Record* e, unsigned from, unsigned to, Record* out) {
    for (; b < e; ++b) {
        const unsigned f = std::max<unsigned>(b->first, from), l = std::min<unsigned>(b->first + b->count, to);
        if (l <= f) continue;
        *out = *b; out->first = (uint16_t)f; out->count = (uint16_t)(l - f); ++out;
    }
    return out;
}
// How many threads to wake for this much work. The step has 16 ms, so a small one need not take cores away from the picture: waking five threads for
// 2 ms of work cost the slowest 1 % of the pictures 10 to 15 % (docs/dev/SLOW_FRAMES.md). A burst of glass (90 ms) still gets them all.
constexpr double kPerThread = 1500;                              // us
int Helpers(double expectedUs, int threads) { return (int)std::min<double>(expectedUs / kPerThread, threads); }

// Count the calling PhysX thread too. When helpers wake together, a game
// thread that yielded at the frame fence can miss its turn even after the
// renderer drains the command ring. Leave room for the game, renderer and
// graphics driver. Keep the old budget on small machines and explicit settings.
int Budget(int available, int requested, bool reserve) {
    if (requested > 0) return std::min(requested, 32);
    int count = available - 2;
    if (reserve && count > 4) count = std::max(4, available - 4);
    return std::clamp(count, 1, 12);
}
// Into how many ranges of particles a packet is cut, for pieces of about `unit` tests.
unsigned Pieces(const Span& s, unsigned unit) {
    if (s.units <= unit || s.hi <= s.lo + 1) return 1;
    return std::min({ (s.units + unit - 1) / unit, s.hi - s.lo, 64u });
}

constexpr int kArgs = 13;
struct Call { void* self; void* a[kArgs]; unsigned local[2]; unsigned units; };
using Packet_t = void(__fastcall*)(void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*);
Packet_t packet;
void Run(Call& c) {
    void** a = c.a;
    packet(c.self, nullptr, a[0], a[1], a[2], a[3], a[4], a[5], c.local, a[7], a[8], a[9], a[10], a[11], a[12]);
}

// ---- helpers that sleep between the steps
struct Pool {
    std::vector<Call>* work = nullptr; std::atomic<unsigned> next{ 0 }; std::atomic<int> busy{ 0 }; std::atomic<unsigned> us{ 0 };
    HANDLE go = nullptr, done = nullptr; int threads = 0; unsigned short x87 = 0; unsigned sse = 0;
    void Take() {
        const double t = ub::Now();
        for (unsigned i; (i = next.fetch_add(1)) < work->size();) Run((*work)[i]);
        us.fetch_add((unsigned)((ub::Now() - t) * 1e6));            // time all threads worked, to know what a test costs
    }
    static DWORD WINAPI Main(void* p) {
        Pool& o = *(Pool*)p;
        for (;;) {
            WaitForSingleObject(o.go, INFINITE);
            unsigned short cw = o.x87; __asm fldcw cw
            _mm_setcsr(o.sse);                                      // the same arithmetic as on the physics thread
            o.Take();
            if (o.busy.fetch_sub(1) == 1) SetEvent(o.done);
        }
    }
    bool Start(int n) {
        go = CreateSemaphoreA(nullptr, 0, 64, nullptr); done = CreateEventA(nullptr, FALSE, FALSE, nullptr);
        for (int i = 0; go && done && i < n; ++i) if (HANDLE h = CreateThread(nullptr, 1 << 20, Main, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr)) { ++threads; CloseHandle(h); }
        return threads > 0;
    }
    void Do(std::vector<Call>& w, int helpers) {
        unsigned short cw; __asm fnstcw cw
        x87 = cw; sse = _mm_getcsr(); work = &w; next = 0; us = 0;
        helpers = std::min({ helpers, threads, (int)w.size() - 1 });
        if (helpers > 0) {
            busy = helpers;
            // If nobody was woken, the caller owns every piece and nobody will signal done.
            if (!ReleaseSemaphore(go, helpers, nullptr)) { busy = 0; helpers = 0; }
        }
        Take();
        if (helpers > 0) WaitForSingleObject(done, INFINITE);       // each has taken its last piece already
    }
};
// The stage must never collect work without the packet hook. PatchCall checks
// the destination again and leaves read-only code alone if protection fails.
bool HookBoth(uintptr_t packetSite, uintptr_t packetTarget, void* collect,
              uintptr_t stageSite, uintptr_t stageTarget, void* stage) {
    if (!ub::PatchCall(packetSite, packetTarget, collect, "PhysX packet")) return false;
    if (ub::PatchCall(stageSite, stageTarget, stage, "PhysX stage")) return true;
    // Collect just forwards calls without Stage, even if restoration also fails.
    if (!ub::PatchCall(packetSite, (uintptr_t)collect, (void*)packetTarget, "restore PhysX packet"))
        ub::Log("effects cores: could not restore the packet call, forwarding it");
    return false;
}
} // namespace cores

#ifndef UB_CORES_TEST
namespace {
using namespace cores;
// The same code in the two builds of the library the game can end up with: its own, and the 2.8.0 of an installed "PhysX System Software".
struct Build { const char* name; unsigned stage, stageCall, packet, packetCall; };
constexpr Build kBuilds[] = { { "2.8.0.7 of the game", 0x1B7240, 0x1B306C, 0x1B7170, 0x1B72FF }, { "2.8.0 of the system", 0x2B4030, 0x28E4DC, 0x2B3F60, 0x2B40EF } };
using Stage_t = int(__fastcall*)(void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*);
Stage_t oStage; Pool g_pool;
std::atomic_flag g_inUse = ATOMIC_FLAG_INIT;                        // one particle system at a time gets the helpers, another one goes the original way
thread_local bool t_collect;
std::vector<Call> g_calls, g_pieces; std::vector<Record> g_records;
double g_cost = 20;                                                 // us per test, measured
std::atomic<unsigned> g_stages{ 0 }, g_shared{ 0 }, g_busyUs{ 0 }, g_worst{ 0 }, g_alone{ 0 }, g_aloneUs{ 0 };

ub::MemoryWarning noPacketMemory;
void Serial() {
    noPacketMemory("parallel particle collisions");
    for (auto& c : g_calls) Run(c);
    g_calls.clear();
}
void __fastcall Collect(void* self, void* edx, void* a1, void* a2, void* a3, void* a4, void* a5, void* a6, void* a7, void* a8, void* a9, void* a10, void* a11, void* a12, void* a13) {
    if (!t_collect) return packet(self, edx, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13);
    Call c{ self, { a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13 } };
    memcpy(c.local, a7, sizeof c.local);                            // the stage uses this place again for the next packet
    try { g_calls.push_back(c); }
    catch (const std::exception&) {
        t_collect = false;
        Serial(); // flush earlier packets in order, then pass through the rest of this stage
        packet(self, edx, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13);
    }
}
void Share() {
    unsigned total = 0; for (Call& c : g_calls) total += c.units = Measure((Record*)c.a[1], (Record*)c.a[2]).units;
    if (!total) { for (Call& c : g_calls) Run(c); return; }
    const double t = ub::Now(), expected = total * g_cost; const int helpers = Helpers(expected, g_pool.threads), threads = helpers + 1;
    if (!helpers) { for (Call& c : g_calls) Run(c); g_cost = std::clamp(g_cost + .3 * ((ub::Now() - t) * 1e6 / total - g_cost), .05, 500.0); return; } // not worth waking anybody
    // Pieces of about a quarter of a fair share, not shorter than 60 us. The biggest first.
    const unsigned unit = std::max(1u, (unsigned)(std::max(expected / (threads * 4), 60.0) / g_cost));
    try {
        size_t need = 0;
        for (Call& c : g_calls) {
            const auto b = (Record*)c.a[1], e = (Record*)c.a[2];
            const unsigned pieces = Pieces(Measure(b, e), unit);
            if (size_t(e - b) > (g_records.max_size() - need) / pieces) return Serial();
            need += pieces * size_t(e - b);
        }
        if (g_records.size() < need) g_records.resize(need + need / 2);
        Record* out = g_records.data(); g_pieces.clear();
        for (Call& c : g_calls) {
            const Record *b = (Record*)c.a[1], *e = (Record*)c.a[2]; const Span s = Measure(b, e); const unsigned n = Pieces(s, unit);
            if (n <= 1) { g_pieces.push_back(c); continue; }
            for (unsigned i = 0; i < n; ++i) {
                Record* end = Cut(b, e, s.lo + (s.hi - s.lo) * i / n, s.lo + (s.hi - s.lo) * (i + 1) / n, out);
                if (end == out) continue;
                Call p = c; p.a[1] = out; p.a[2] = end; p.units = Measure(out, end).units; g_pieces.push_back(p); out = end;
            }
        }
        std::sort(g_pieces.begin(), g_pieces.end(), [](const Call& a, const Call& b) { return a.units > b.units; });
    } catch (const std::exception&) {
        // No worker has seen any split, so replay the untouched original list exactly once.
        g_pieces.clear();
        return Serial();
    }
    g_pool.Do(g_pieces, helpers);
    g_cost = std::clamp(g_cost + .3 * ((double)g_pool.us.load() / total - g_cost), .05, 500.0);
    g_shared.fetch_add(1, std::memory_order_relaxed);
}
int __fastcall Stage(void* self, void* edx, void* a1, void* a2, void* a3, void* a4, void* a5, void* a6, void* a7, void* a8, void* a9, void* a10, void* a11, void* a12, void* a13, void* a14) {
    if (t_collect || g_inUse.test_and_set(std::memory_order_acquire)) {
        const double t0 = ub::Now(); const int r0 = oStage(self, edx, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14);
        const unsigned us = unsigned((ub::Now() - t0) * 1e6);
        ub::Shared().collisionUs.fetch_add(us, std::memory_order_relaxed);
        g_alone.fetch_add(1); g_aloneUs.fetch_add(us); return r0;
    }
    const double t = ub::Now(); g_calls.clear(); t_collect = true;
    int r = oStage(self, edx, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14);
    const bool staged = t_collect;
    t_collect = false;
    if (staged) Share();
    const unsigned us = (unsigned)((ub::Now() - t) * 1e6);
    ub::Shared().collisionUs.fetch_add(us, std::memory_order_relaxed);
    g_stages.fetch_add(1, std::memory_order_relaxed); g_busyUs.fetch_add(us, std::memory_order_relaxed); if (us > g_worst.load(std::memory_order_relaxed)) g_worst = us;
    g_inUse.clear(std::memory_order_release);
    return r;
}
bool Is(const char* at, const void* bytes, size_t n) { return !memcmp(at, bytes, n); }

// First engine tick: the PhysX library is loaded, no scene has been moved yet.
void Ready() {
    char* m = (char*)GetModuleHandleA("PhysXCore.dll"); if (!m) { ub::Log("effects cores: no PhysXCore.dll"); return; }
    ub::paths::Path name{};
    if (GetModuleFileNameW((HMODULE)m, name, _countof(name)) >= _countof(name)) name[0] = 0;
    const ub::paths::Utf8 path(name);
    const unsigned size = ((IMAGE_NT_HEADERS*)(m + ((IMAGE_DOS_HEADER*)m)->e_lfanew))->OptionalHeader.SizeOfImage; const Build* found = nullptr;
    for (const Build& b : kBuilds) if (std::max(b.stage, b.stageCall) + 0x100 < size
        && Is(m + b.stage, "\x83\xEC\x14\x57\x33\xFF\x39\x7C\x24\x34\x89\x4C\x24\x08", 14) && Is(m + b.packet, "\x83\xEC\x14\x56\x8B\x74\x24\x20\x3B\x74\x24\x24", 12)) { found = &b; break; }
    if (!found) { ub::Log("effects cores: SKIP, unknown PhysX version, %s", path.text); return; }
    auto aims = [&](unsigned call, unsigned target) { return m[call] == '\xE8' && call + 5 + *(int*)(m + call + 1) == target; };
    if (!aims(found->stageCall, found->stage) || !aims(found->packetCall, found->packet)) { ub::Log("effects cores: another tool (UnhobbleX) spreads the work already, leaving it to that"); return; }
    DWORD_PTR mine = 0, all; GetProcessAffinityMask(GetCurrentProcess(), &mine, &all); int n = 0; for (; mine; mine &= mine - 1) ++n;
    const int want = Budget(n, ub::CfgInt("Physics", "EffectsCores", 0), ub::CfgBool("Physics", "ReserveFrameCores", true));
    if (want < 2 || !g_pool.Start(want - 1)) { ub::Log("effects cores: 1"); return; }
    oStage = (Stage_t)(m + found->stage); packet = (Packet_t)(m + found->packet);
    if (!HookBoth((uintptr_t)(m + found->packetCall), (uintptr_t)packet, (void*)Collect,
                  (uintptr_t)(m + found->stageCall), (uintptr_t)oStage, (void*)Stage)) {
        ub::Log("effects cores: SKIP, cannot patch PhysX calls");
        return;
    }
    ub::Log("effects cores: %d, PhysX %s, %s", g_pool.threads + 1, found->name, path.text);
}
void Report(float) {
    static double next; const double now = ub::Now(); if (now < next || !oStage) return; next = now + 5;
    const unsigned n = g_stages.exchange(0), s = g_shared.exchange(0), us = g_busyUs.exchange(0), w = g_worst.exchange(0);
    static int left = 20; if (n && left-- > 0) ub::Log("effects cores: %u particle steps, %u of them shared, %.0f us on average, longest %.1f ms", n, s, (double)us / n, w / 1000.0);
    const unsigned a = g_alone.exchange(0), au = g_aloneUs.exchange(0); if (a) ub::Log("effects cores: %u more on one core, %.0f us on average", a, (double)au / a);
}
// The game's PhysX loader prefers the library of an installed "PhysX System Software", so the physics depended on what else is on the machine. Hand it
// the library that came with the game. UnhobbleX, in the place of the loader, does the same by itself.
HMODULE(WINAPI* oLoadA)(LPCSTR); HMODULE(WINAPI* oLoadW)(LPCWSTR);
HMODULE WINAPI LoadCore(LPCSTR path) {
    const char* name = path ? strrchr(path, '\\') : nullptr;
    if (name && !_stricmp(name + 1, "PhysXCore.dll")) {
        ub::paths::Path own;
        if (ub::paths::Beside(own, nullptr, L"PhysXCore.dll")) {
            if (HMODULE m = oLoadW(own)) return m;
        }
        ub::Log("effects cores: bundled PhysX unavailable, using loader choice");
    }
    return oLoadA(path);
}
HMODULE WINAPI LoadLoader(LPCWSTR path) {
    HMODULE m = oLoadW(path); static const wchar_t kLoader[] = L"PhysXLoader.dll"; const size_t n = path ? wcslen(path) : 0, k = std::size(kLoader) - 1;
    if (m && !oLoadA && n >= k && !_wcsicmp(path + n - k, kLoader)) ub::HookImport("KERNEL32.dll", "LoadLibraryA", (void*)LoadCore, (void**)&oLoadA, m);
    return m;
}
bool Early() {
    if (ub::CfgBool("Physics", "OwnPhysX", true)) ub::HookImport("KERNEL32.dll", "LoadLibraryW", (void*)LoadLoader, (void**)&oLoadW);
    return true;
}
} // namespace
UB_MODULE(effects_cores, "EffectsCores", Early, Ready, nullptr, Report);
#endif
