// Tries to break src/core/heap.cpp: every block carries a pattern that is checked in full, threads come and go while others free their blocks,
// the address space runs out, and the process ends in the middle of it all. Argument "exit": the child used for the last one.
#include "../src/core/heap.cpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>
#include <exception>
#include <vector>

static std::atomic<int> g_logs;
namespace ub {
void Log(const char*, ...) { ++g_logs; }
bool CfgBool(const char*, const char*, bool def) { return def; }
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
ModuleReg::ModuleReg(Module*) {}
}
static std::atomic<int> g_fails;
static void Expect(bool ok, const char* what) { if (!ok && ++g_fails < 20) { printf("FAIL: %s\n", what); } }

// ---- stands in for the original manager behind the proxy: one lock, and it dies loudly on a block that is not its own
struct Original {
    static constexpr uint32_t kMine = 0x0419C41A;
    CRITICAL_SECTION cs; void* lists[512] = {}; std::atomic<int> live{ 0 }; bool full = false;
    Original() { InitializeCriticalSectionAndSpinCount(&cs, 4000); }
    void* Malloc(uint32_t n) {
        if (full || n > 0x7FFFFFFF) return nullptr;
        EnterCriticalSection(&cs);
        uint32_t k = (n + 63) / 64; void* r = k < 512 ? lists[k] : nullptr;
        if (r) lists[k] = *(void**)r;
        LeaveCriticalSection(&cs);
        if (!r) { r = malloc((k < 512 ? k * 64 : n) + 16); if (!r) return nullptr; r = (char*)r + 16; }
        ((uint32_t*)r)[-1] = kMine; ((uint32_t*)r)[-2] = n; ++live;
        return r;
    }
    void Free(void* p) {
        if (((uint32_t*)p)[-1] != kMine) { printf("FAIL: the original manager got a block that is not its own\n"); TerminateProcess(GetCurrentProcess(), 3); }
        --live;
        uint32_t k = (((uint32_t*)p)[-2] + 63) / 64;
        if (k >= 512) { free((char*)p - 16); return; }
        EnterCriticalSection(&cs); *(void**)p = lists[k]; lists[k] = p; LeaveCriticalSection(&cs);
    }
};
static Original g_original;
static std::atomic<uint64_t> g_asked;                                         // allocations that ours passed on
static void* __fastcall OrigMalloc(void*, void*, uint32_t n, uint32_t) { ++g_asked; return g_original.Malloc(n); }
static void __fastcall OrigFree(void*, void*, void* p) { g_original.Free(p); }
static void* __fastcall OrigRealloc(void*, void*, void* p, uint32_t n, uint32_t) {
    if (!p) return g_original.Malloc(n);
    void* r = n ? g_original.Malloc(n) : nullptr;
    uint32_t old = ((uint32_t*)p)[-2];
    if (r) memcpy(r, p, old < n ? old : n);
    g_original.Free(p);
    return r;
}
static void* Malloc(uint32_t n, uint32_t align = 8) { return HookMalloc(nullptr, nullptr, n, align); }
static void* Realloc(void* p, uint32_t n, uint32_t align = 8) { return HookRealloc(nullptr, nullptr, p, n, align); }
static void Free(void* p) { HookFree(nullptr, nullptr, p); }

static bool AllZero(const void* p, uint32_t n) { auto b = (const uint8_t*)p; while (n && (uintptr_t)b & 3) { if (*b++) return false; --n; } for (; n >= 4; n -= 4, b += 4) if (*(uint32_t*)b) return false; while (n--) if (*b++) return false; return true; }
static uint32_t HeldKB() { return (uint32_t)heap::g_held * 64; }
static uint32_t PagesInUse() {      // pages that belong to some heap
    uint32_t n = 0;
    for (auto p : heap::g_map) if (p && p->owner) ++n;
    return n;
}

// ---- 1. the contract of the three functions
static void Contract() {
    for (uint32_t n = 0; n <= 32768; ++n) for (uint32_t a : { 8u, 16u }) {
        uint32_t b = heap::BinOf(n, a);
        Expect(b < heap::kBins && heap::kBinBytes[b] >= n && !(a == 16 && heap::kBinBytes[b] % 16) && !(b > 1 && heap::kBinBytes[b - 1] >= n), "size class");
    }
    for (uint32_t a : { 8u, 16u, 32u, 64u, 128u, 256u, 4096u, 32768u }) for (uint32_t n : { 0u, 1u, 13u, 100u, 5000u, 32768u, 40000u }) {
        void* p = Malloc(n, a);
        Expect(p && ((uintptr_t)p & (a - 1)) == 0, "alignment");
        memset(p, 0xCC, n); Free(p);
    }
    Free(nullptr);
    void* z = Realloc(nullptr, 0); Expect(z != nullptr, "Realloc(null, 0) is Malloc(0)");
    Expect(Realloc(z, 0) == nullptr, "Realloc(p, 0) frees");
    Expect(Malloc(0xFFFFFFF0u) == nullptr, "absurd size");

    // resize through every size and back, contents checked
    std::mt19937 rng(1);
    uint8_t* p = nullptr; uint32_t have = 0;
    for (int i = 0; i < 20000; ++i) {
        uint32_t n = 1 + rng() % (i % 10 == 0 ? 400000 : 3000);
        p = (uint8_t*)Realloc(p, n, i & 1 ? 8 : 16);
        for (uint32_t k = 0, m = have < n ? have : n; k < m; k += 97) if (p[k] != (uint8_t)k) { Expect(false, "contents after Realloc"); break; }
        for (uint32_t k = 0; k < n; ++k) p[k] = (uint8_t)k;
        have = n;
    }
    Free(p);
    // the original resizes 33000 to 34000 in place; ours must not copy it around either
    void* a = Malloc(33000); void* b = Realloc(a, 34000); Expect(a == b, "large block stays while two thirds used"); b = Realloc(b, 33100); Expect(a == b, "and back"); Free(b);

    // blocks from before the hook
    void* old = g_original.Malloc(100); memset(old, 7, 100);
    old = Realloc(old, 5000); Expect(((uint8_t*)old)[99] == 7 && !heap::PageOf(old), "an old block stays with the original manager"); Free(old);
    old = g_original.Malloc(10); Expect(Realloc(old, 0) == nullptr, "old block, Realloc 0"); Expect(g_original.live == 0, "old blocks all returned");

    SetLastError(1234); for (int i = 0; i < 5000; ++i) { void* q = Malloc(1 + i * 7); Free(q); } Expect(GetLastError() == 1234, "GetLastError survives");

    void* big = Malloc(50000); Free(big); int logs = g_logs; Free(big); Expect(g_logs == logs + 1, "a large block given back twice is reported and ignored");
    void *b1 = Malloc(50000), *b2 = Malloc(50000); Expect(b1 != b2, "and not handed out twice"); Free(b1); Free(b2);
}

// ---- 2. memory the original would have taken fresh from Windows is zero here too
static void Zeros() {
    for (uint32_t n : { 33000u, 60000u, 65536u, 70000u, 200000u, 1000000u, 3000000u }) for (int i = 0; i < 4; ++i) {
        auto* p = (uint8_t*)Malloc(n - i * 50); Expect(AllZero(p, n - i * 50), "large block is zero");
        memset(p, 0xEE, n - i * 50); Free(p);
    }
    auto* g = (uint8_t*)Malloc(33000); memset(g, 0xEE, 33000); g = (uint8_t*)Realloc(g, 60000);
    Expect(AllZero(g + 33000, 27000), "grown part of a large block is zero"); memset(g, 0xEE, 60000); Free(g);
    std::thread([] {                                                          // a heap with nothing in it: a page whose blocks are all back starts over with zeros
        for (uint32_t n : { 1u, 16u, 100u, 600u, 5000u, 20000u, 32768u }) {
            std::vector<void*> v;
            for (int round = 0; round < 3; ++round) {
                for (uint32_t i = 0; i < 3 * 65536 / n && i < 9000; ++i) { void* p = Malloc(n); if (!AllZero(p, n)) { Expect(false, "blocks of an empty page are zero"); break; } memset(p, 0xEE, n); v.push_back(p); }
                for (void* p : v) Free(p);
                v.clear();
            }
        }
    }).join();
}

// ---- 3. the storm. Blocks travel between threads through one table; whoever takes one checks every byte.
struct Block { uint32_t size, seed; };                                        // at the start of the block, the rest is filled from the seed
static void Fill(void* p, uint32_t n, uint32_t seed) {
    auto* b = (Block*)p; b->size = n; b->seed = seed;
    memset(b + 1, (int)(seed & 0xFF), n - 8);
}
static bool Good(const void* p, uint32_t check) {
    auto* b = (const Block*)p;
    if (b->size < 8 || b->size > 5000000) return false;
    uint32_t w = (b->seed & 0xFF) * 0x01010101u, n = (check < b->size ? check : b->size) - 8; auto* c = (const uint8_t*)(b + 1);
    for (; n >= 4; n -= 4, c += 4) if (*(const uint32_t*)c != w) return false;
    while (n--) if (*c++ != (uint8_t)w) return false;
    return true;
}
static std::atomic<void*> g_table[8192];
static std::atomic<uint64_t> g_ops, g_refused;
static uint32_t g_slots = 8192, g_life = 6000;                                // fewer slots and shorter lives: more fights over the same pages
static uint32_t SomeSize(std::mt19937& r) {
    uint32_t k = r() % 1000;
    return 8 + (k < 700 ? r() % 256 : k < 930 ? r() % 4000 : k < 990 ? r() % 32700 : k < 999 ? r() % 200000 : r() % 3000000);
}
static void Worker(uint32_t seed, int ops) {
    std::mt19937 r(seed);
    for (int i = 0; i < ops; ++i) {
        auto& slot = g_table[r() % g_slots];
        void* p = slot.exchange(nullptr);
        uint32_t what = r() % 8;
        if (p && !Good(p, ~0u)) { Expect(false, "a block was damaged"); continue; }
        if (p && what < 3) { Free(p); p = nullptr; }
        else if (p && what == 3) {
            uint32_t had = ((Block*)p)->size, n = SomeSize(r); void* q = Realloc(p, n);
            if (!q) { ++g_refused; Expect(Good(p, ~0u), "a refused Realloc leaves the block alone"); Free(p); p = nullptr; }
            else { uint32_t was = ((Block*)q)->size; Expect(was == had && Good(q, n), "contents after a Realloc in the storm"); Fill(q, n, r()); p = q; }
        } else if (!p) {
            uint32_t n = SomeSize(r);
            p = Malloc(n, r() & 1 ? 8 : 16);
            if (!p) ++g_refused;
            else { if (n > heap::kMaxSmall && heap::PageOf(p)) Expect(AllZero(p, n), "large block in the storm is zero"); Fill(p, n, r()); }
        }
        if (p) { void* there = slot.exchange(p); if (there) { Expect(Good(there, ~0u), "a block was damaged (2)"); Free(there); } }
        ++g_ops;
    }
}
static void Storm(double seconds) {
    using C = std::chrono::steady_clock;
    g_ops = g_refused = 0;
    const uint64_t asked = g_asked;
    auto end = C::now() + std::chrono::duration<double>(seconds);
    std::atomic<int> born{ 0 };
    std::vector<std::thread> lanes;
    for (int k = 0; k < 8; ++k) lanes.emplace_back([&, k] {                   // four lanes start a new thread every few milliseconds, four stay
        std::mt19937 r(k + 77);
        while (C::now() < end) { 
            ++born;
            if (k >= 4) { Worker(r(), 20000); continue; }
            try { std::thread(Worker, r(), 1 + r() % g_life).join(); } catch (const std::system_error&) { Worker(r(), 200); }   // no room for its stack
        }
    });
    for (auto& t : lanes) t.join();
    if (!g_original.full && g_asked != asked) printf("storm: %llu allocations went to the original manager\n", (unsigned long long)(g_asked - asked));
    Expect(g_original.full || g_asked == asked, "nothing goes to the original manager while there is memory");
    printf("storm: %.1f million operations, %d threads or rounds, %llu refused, %u MB held at the end\n", (double)g_ops / 1e6, (int)born, (unsigned long long)g_refused.load(), HeldKB() / 1024);
    for (auto& s : g_table) if (void* p = s.exchange(nullptr)) { Expect(Good(p, ~0u), "a block was damaged (3)"); Free(p); }
}
// Everything given back: only the reserves may be left, and one spare page per size for this thread.
static void NothingLeft(const char* when) {
    uint32_t pages = PagesInUse(), limit = heap::kBins;
    if (pages > limit) printf("%s: %u pages in use\n", when, pages);
    Expect(pages <= limit, "pages left behind");
    Expect(HeldKB() <= 33 * 1024 + limit * 64, "memory left behind");
}

// ---- 4. a loading thread fills memory and ends, another thread gives everything back
static void Loader() {
    std::vector<void*> v;
    std::thread([&] { std::mt19937 r(5); for (uint32_t sum = 0; sum < 150u << 20; ) { uint32_t n = 16 + r() % 3000; v.push_back(Malloc(n)); sum += n; } }).join();
    uint32_t full = HeldKB();
    for (void* p : v) Free(p);
    printf("loading thread: %u MB, after everything was given back by another thread %u MB\n", full / 1024, HeldKB() / 1024);
    NothingLeft("loader");
}

// ---- 5. allocations from thread end callbacks that run before and after ours
static DWORD g_early, g_late;
static std::atomic<int> g_callbacks;
static void WINAPI AtThreadEnd(void* p) {
    ++g_callbacks;
    Expect(Good(p, ~0u), "block kept until the thread end"); Free(p);
    void* q[50]; for (int i = 0; i < 50; ++i) { q[i] = Malloc(40 + i * 100); Fill(q[i], 40 + i * 100, i); }
    for (void* x : q) { x = Realloc(x, 9000); Expect(((Block*)x)->size >= 40, "resize at thread end"); Free(x); }
}
static void Callbacks() {
    g_late = FlsAlloc(AtThreadEnd);
    std::vector<std::thread> t;
    for (int i = 0; i < 40; ++i) t.emplace_back([i] {
        for (DWORD s : { g_early, g_late }) { void* p = Malloc(300 + i); Fill(p, 300 + i, i); FlsSetValue(s, p); }
        Worker(i, 500);
    });
    for (auto& x : t) x.join();
    Expect(g_callbacks == 80, "both callbacks ran");
    for (auto& s : g_table) if (void* p = s.exchange(nullptr)) Free(p);
    Expect(g_original.live == 0, "blocks from ending threads returned");
    NothingLeft("callbacks");
}

// ---- more threads at once than there are heaps: the rest uses the original manager, and all of them free each other's blocks
static void TooManyThreads() {
    constexpr int kCount = heap::kMaxHeaps + 60;
    static std::atomic<void*> kept[kCount]; static std::atomic<int> here{ 0 };
    const uint64_t asked = g_asked;
    std::vector<HANDLE> t;
    for (int i = 0; i < kCount; ++i) {
        HANDLE h = CreateThread(nullptr, 65536, [](void* a) -> DWORD {
            int i = (int)(intptr_t)a; void* p = Malloc(500); Fill(p, 500, i); kept[i] = p;
            ++here; while (here < kCount) Sleep(1);
            p = kept[(i + 1) % kCount].exchange(nullptr); Expect(Good(p, ~0u), "block of another thread, too many threads"); p = Realloc(p, 900); Free(p);
            return 0; }, (void*)(intptr_t)i, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (!h) { Expect(false, "start 316 threads"); TerminateProcess(GetCurrentProcess(), 3); }
        t.push_back(h);
    }
    for (HANDLE h : t) { WaitForSingleObject(h, INFINITE); CloseHandle(h); }
    Expect(g_asked > asked, "there really were too many threads");
    Expect(g_original.live == 0, "blocks of threads without a heap returned");
    uint32_t parked = 0; for (auto& h : heap::g_heaps) parked += h.state == heap::kParked;
    Expect(parked >= heap::kMaxHeaps - 1, "every heap can be used again");
    NothingLeft("too many threads");
}

// ---- 6. almost no addresses left
static void NearlyFull() {
    std::vector<void*> wall, v;
    wall.reserve(40000); v.reserve(400000);
    void* doors[48]; for (void*& d : doors) d = VirtualAlloc(nullptr, 1 << 20, MEM_RESERVE, PAGE_NOACCESS);
    for (uint32_t n = 256u << 20; n >= 65536; n /= 2) while (void* p = VirtualAlloc(nullptr, n, MEM_RESERVE, PAGE_NOACCESS)) wall.push_back(p);
    for (void* d : doors) VirtualFree(d, 0, MEM_RELEASE);                     // 48 MB are open again
    g_original.full = true;
    Storm(1.5);
    Expect(g_refused > 0, "the wall was really hit");
    Expect(heap::g_low, "low room was noticed");
    // fill to the brim on one thread: small sizes borrow bigger blocks, nothing overlaps, and a Realloc that fails changes nothing
    for (uint32_t n = 100000; n >= 8; n = n * 2 / 3) while (void* p = Malloc(n)) { Fill(p, n, (uint32_t)v.size()); v.push_back(p); }
    for (size_t i = 0; i < v.size(); i += 50) Expect(Realloc(v[i], 4000000) == nullptr, "Realloc refused");
    for (void* p : v) { if (!Good(p, ~0u)) { Expect(false, "damaged at the brim"); break; } }
    for (void* p : v) Free(p);
    g_original.full = false;
    for (void* p : wall) VirtualFree(p, 0, MEM_RELEASE);
    void* p = Malloc(100u << 20); Expect(p != nullptr, "recovers"); Free(p);
    NothingLeft("nearly full");
}

// ---- 7. the process ends while threads are busy: it must neither hang nor crash
// The test's own C++ may give up, for example when Windows refuses a new thread while the process ends. That is not the heap's fault. Per thread in this C++ library.
static void Own() { std::set_terminate([] { TerminateProcess(GetCurrentProcess(), 78); }); }
static int Child() {
    Own();
    static std::vector<std::thread> t;
    for (int i = 0; i < 6; ++i) t.emplace_back([i] { Own(); for (uint32_t s = i;; s += 10) std::thread([s] { Own(); Worker(s, 300); }).join(); });
    for (int i = 0; i < 4; ++i) t.emplace_back([i] { Own(); Worker(1000 + i, 1 << 30); });
    Worker(5, 20000);
    Sleep(5);
    ExitProcess(42);
}
static void Exits(const char* self) {
    int bad = 0;
    for (int i = 0; i < 25; ++i) {
        char cmd[600]; sprintf_s(cmd, "\"%s\" exit", self);
        STARTUPINFOA si{ sizeof si }; PROCESS_INFORMATION pi;
        if (!CreateProcessA(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) { Expect(false, "start child"); return; }
        DWORD code = 0;
        // Two cores and the long time slices of Windows Server need up to 4.4 s for this. A real hang never ends.
        if (WaitForSingleObject(pi.hProcess, 60000) != WAIT_OBJECT_0) { TerminateProcess(pi.hProcess, 9); ++bad; printf("child %d hangs\n", i); }
        else { GetExitCodeProcess(pi.hProcess, &code); if (code == 3 || (code & 0xF0000000u) == 0xC0000000u) { ++bad; printf("child %d: exit code %08lX\n", i, code); } }
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
    Expect(bad == 0, "clean process exit");
}

// ---- speed
static void* volatile g_sink;
template <class F> static double Ns(int n, F f) { auto a = std::chrono::high_resolution_clock::now(); f(); return std::chrono::duration<double, std::nano>(std::chrono::high_resolution_clock::now() - a).count() / n; }
static void Speed() {
    constexpr int N = 2000000;
    auto pairs = [](auto get, auto put) { return [=] { for (int i = 0; i < N; ++i) { uint32_t n = 32 + (i & 7) * 32; void* p = get(n); g_sink = p; put(p); } }; };
    auto oget = [](uint32_t n) { return g_original.Malloc(n); }; auto oput = [](void* p) { g_original.Free(p); };
    auto hget = [](uint32_t n) { return Malloc(n); }; auto hput = [](void* p) { Free(p); };
    double o1 = Ns(N, pairs(oget, oput)), h1 = Ns(N, pairs(hget, hput));
    std::vector<void*> base; for (int k = 0; k < 8; ++k) base.push_back(Malloc(32 + k * 32));      // as in the game: other blocks of that size are alive
    double h1b = Ns(N, pairs(hget, hput));
    for (void* p : base) Free(p);
    double o2 = Ns(N, [&] { std::thread a(pairs(oget, oput)), b(pairs(oget, oput)); a.join(); b.join(); });
    double h2 = Ns(N, [&] { std::thread a(pairs(hget, hput)), b(pairs(hget, hput)); a.join(); b.join(); });
    // one thread allocates, the other frees
    auto pass = [](auto get, auto put) { return [=] {
        static std::atomic<void*> ring[1024];
        std::thread t([=] { for (int i = 0; i < N; ++i) { void* p; while (!(p = ring[i & 1023].load(std::memory_order_acquire))) _mm_pause(); ring[i & 1023].store(nullptr, std::memory_order_release); put(p); } });
        for (int i = 0; i < N; ++i) { void* p = get(64 + (i & 3) * 64); while (ring[i & 1023].load(std::memory_order_acquire)) _mm_pause(); ring[i & 1023].store(p, std::memory_order_release); }
        t.join(); }; };
    double o3 = Ns(N, pass(oget, oput)), h3 = Ns(N, pass(hget, hput));
    double big = Ns(20000, [] { for (int i = 0; i < 20000; ++i) { void* p = Malloc(50000); ((char*)p)[i & 4095] = 1; Free(p); } });
    double win = Ns(5000, [] { for (int i = 0; i < 5000; ++i) { auto* p = (char*)VirtualAlloc(nullptr, 53248, MEM_COMMIT, PAGE_READWRITE); for (int k = 0; k < 50000; k += 4096) p[k] = 1; VirtualFree(p, 0, MEM_RELEASE); } });
    printf("ns for Malloc+Free, one lock -> ours: one thread %.1f -> %.1f (page otherwise empty) %.1f (page in use) | two threads %.1f -> %.1f | other thread frees %.1f -> %.1f\n", o1, h1, h1b, o2, h2, o3, h3);
    printf("50 KB block: from Windows each time %.0f ns, ours %.0f ns\n", win, big);
}

static LONG WINAPI Crash(EXCEPTION_POINTERS* e) {
    char b[160]; DWORD w; int n = sprintf_s(b, "FAIL: crash %08lX at %p (module at %p), address %p\n", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress, (void*)GetModuleHandleA(nullptr), (void*)e->ExceptionRecord->ExceptionInformation[1]);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, n, &w, nullptr);
    TerminateProcess(GetCurrentProcess(), 3); return 0;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetUnhandledExceptionFilter(Crash);
    g_early = FlsAlloc(AtThreadEnd);
    oMalloc = OrigMalloc; oRealloc = OrigRealloc; oFree = OrigFree;
    if (!heap::Start()) { printf("no thread storage\n"); return 1; }
    if (argc > 1) return Child();
    Contract(); Zeros(); NothingLeft("contract");
    Storm(2.5); NothingLeft("storm");
    g_slots = 48; g_life = 60; Storm(1.5); NothingLeft("tight storm"); g_slots = 8192; g_life = 6000;
    Loader(); Callbacks(); TooManyThreads(); NearlyFull(); Exits(argv[0]); Speed();
    printf("%d failures\n", (int)g_fails);
    return g_fails != 0;
}
