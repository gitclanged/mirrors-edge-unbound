// The engine's memory manager without its global lock. docs/dev/HEAP.md has the reasoning and the list of things that must stay true.
//
// Every thread has its own heap: 64 KB pages, each cut into blocks of one size. Taking and giving back a block on the thread that owns the page
// needs no lock. Above 32 KB a block is its own piece of Windows memory.
//
// The one rule: a page is only ever touched by whoever holds the heap in page->owner. That is the thread it belongs to, or, when that thread has
// ended, whoever moved the heap from Parked to Busy. Everybody else may only push a block onto owner->remote. A block that waits there still
// counts as used, so its page cannot go away, and heaps are never freed, so the push cannot hit dead memory.
#include "core.h"
#include <cstring>
#include <emmintrin.h>
#include <intrin.h>

#pragma warning(disable: 4324)   // padding from alignas is the point

namespace heap {
constexpr uint32_t kBins = 41, kPageBytes = 65536, kMaxSmall = 32768, kMaxHeaps = 256;
constexpr uint16_t kLarge = 0xFFFF;
constexpr uint32_t kMaxFreePages = 256, kMaxFreePagesLow = 16;             // 16 MB kept for reuse, 1 MB when addresses run out
constexpr uint32_t kCachedKinds = 32, kMaxLargeCache = 16u << 20;          // blocks up to 2 MB are kept for reuse, 16 MB in total
constexpr uint64_t kLowRoom = 384ull << 20, kEnoughRoom = 512ull << 20;    // address space left

constexpr uint32_t kBinBytes[kBins] = {
    8, 16, 32, 48, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 448, 512, 640, 768, 896, 1024, 1280, 1536, 1792, 2048,
    2560, 3072, 3584, 4096, 5120, 6144, 7168, 8192, 10240, 12288, 14336, 16384, 20480, 24576, 28672, 32768 };

inline uint32_t BinOf(uint32_t size, uint32_t align) {
    if (align <= 16) {
        if (size <= 8 && align <= 8) return 0;
        if (size <= 128) return size <= 16 ? 1u : (size + 15u) >> 4;
        if (size > kMaxSmall) return kBins;
        unsigned long msb;
        _BitScanReverse(&msb, size - 1u);
        return ((msb - 6u) << 2) + (((size - 1u) >> (msb - 2u)) & 3u) + 5u;
    }
    if ((align & (align - 1u)) || align > kMaxSmall || size > kMaxSmall) return kBins;
    uint32_t b = BinOf(size > align ? size : align, 16);
    while (b < kBins && (kBinBytes[b] & (align - 1u))) ++b;
    return b;
}

struct Heap;
struct alignas(64) Page {
    uint8_t* base;
    void* freeList;
    uint8_t* bump;            // blocks from here to bumpEnd have not been handed out since the page was last empty
    uint8_t* bumpEnd;
    uint8_t* dirtyEnd;        // below this the page was used before
    Heap* volatile owner;     // null for large blocks and pages nobody uses
    Page *next, *prev;
    uint32_t blockBytes;      // size of a block; for a large one the bytes asked for
    uint32_t used;            // blocks handed out, including those waiting on owner->remote
    uint32_t mapped, osBytes, dirtyBytes;   // large only: bytes from Windows, what the original would have taken, bytes that may not be zero
    uint16_t bin;
    bool full, cached;
};
static_assert(sizeof(Page) == 64);
struct Bin { Page* partial; Page* spare; };                                 // spare: an empty page kept so that one block going back and forth is cheap
enum : LONG { kNever, kOwned, kParked, kBusy };
struct alignas(64) Heap {
    void* volatile remote;    // blocks given back by other threads
    volatile LONG state;
    alignas(64) Bin bins[kBins];
    bool keepSpare;
};

static Page* volatile g_map[65536];                                         // by address >> 16. Null: not ours, belongs to the original manager
static Heap g_heaps[kMaxHeaps];
static volatile LONG g_heapCount;
static CRITICAL_SECTION g_lock;                                             // re-entrant like the original's, so a crash report from inside still works
static Page *g_freeHeaders, *g_freePages, *g_largeCache[kCachedKinds + 1];
static uint32_t g_freePageCount, g_largeCacheBytes;
static volatile LONG g_held, g_osCalls, g_logStep = 1, g_failed, g_doubleFree;   // g_held: from Windows, in 64 KB
static volatile bool g_low;
static DWORD g_tls = TLS_OUT_OF_INDEXES, g_fls = FLS_OUT_OF_INDEXES, g_tlsAt;
static BOOLEAN(NTAPI* g_shuttingDown)();
static Heap* const kNoHeap = (Heap*)1;                                      // this thread is ending: it uses the original manager

struct KeepLastError { DWORD e = GetLastError(); ~KeepLastError() { SetLastError(e); } };
struct Lock { Lock() { EnterCriticalSection(&g_lock); } ~Lock() { LeaveCriticalSection(&g_lock); } };

// TlsGetValue would reset GetLastError on every allocation. The first 64 slots are at a fixed place in the thread block.
inline Heap* Mine() { return (Heap*)__readfsdword(g_tlsAt); }

inline void Link(Page*& head, Page* p) { p->prev = nullptr; p->next = head; if (head) head->prev = p; head = p; }
inline void Unlink(Page*& head, Page* p) {
    (p->prev ? p->prev->next : head) = p->next;
    if (p->next) p->next->prev = p->prev;
    p->prev = p->next = nullptr;
}
inline void Zero(uint8_t* b, uint32_t n) {
    if (n > 512) { memset(b, 0, n); return; }
    if (n == 8) { _mm_storel_epi64((__m128i*)b, _mm_setzero_si128()); return; }
    for (uint32_t i = 0; i < n; i += 16) _mm_store_si128((__m128i*)(b + i), _mm_setzero_si128());
}

// ---- memory from Windows
static Page* NewHeaderLocked() {
    if (!g_freeHeaders) {
        auto* s = (Page*)VirtualAlloc(nullptr, kPageBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!s) return nullptr;
        for (uint32_t i = 0; i < kPageBytes / sizeof(Page); ++i) { s[i].next = g_freeHeaders; g_freeHeaders = &s[i]; }
    }
    Page* p = g_freeHeaders;
    g_freeHeaders = p->next;
    memset(p, 0, sizeof *p);
    return p;
}
// Forgets the page. The caller gives the returned address back to Windows, after which it can turn up again anywhere, also in the original manager.
static void* ForgetLocked(Page* p, uint32_t bytes) {
    void* base = p->base;
    g_map[(uintptr_t)base >> 16] = nullptr;
    p->next = g_freeHeaders; g_freeHeaders = p;
    InterlockedExchangeAdd(&g_held, -(LONG)(bytes >> 16));
    return base;
}
static void DropCaches() {
    Lock l;
    while (Page* p = g_freePages) { g_freePages = p->next; VirtualFree(ForgetLocked(p, kPageBytes), 0, MEM_RELEASE); }
    g_freePageCount = 0;
    for (Page*& head : g_largeCache) while (Page* p = head) { Unlink(head, p); VirtualFree(ForgetLocked(p, p->mapped), 0, MEM_RELEASE); }
    g_largeCacheBytes = 0;
}
static uint64_t RoomLeft() { MEMORYSTATUSEX m; m.dwLength = sizeof m; return GlobalMemoryStatusEx(&m) ? m.ullAvailVirtual : ~0ull; }
static uint8_t* FromWindows(uint32_t bytes) {
    KeepLastError keep;
    // Graphics, sound and physics take addresses too and cannot ask us for ours, so stop hoarding in time.
    if ((InterlockedIncrement(&g_osCalls) & 63) == 0) {
        uint64_t room = RoomLeft();
        if (!g_low && room < kLowRoom) { g_low = true; DropCaches(); ub::Log("heap: only %u MB of addresses left, keeping no reserve", (unsigned)(room >> 20)); }
        else if (g_low && room > kEnoughRoom) g_low = false;
    }
    auto* m = (uint8_t*)VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!m) {
        DropCaches();
        m = (uint8_t*)VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!m) {
            if (InterlockedIncrement(&g_failed) == 1)
                ub::Log("heap: OUT OF MEMORY, Windows refused %u KB (%u MB held, %u MB of addresses left)", bytes >> 10, (unsigned)g_held / 16, (unsigned)(RoomLeft() >> 20));
            return nullptr;
        }
    }
    LONG now = InterlockedExchangeAdd(&g_held, (LONG)(bytes >> 16)) + (LONG)(bytes >> 16), step = g_logStep;
    if (now >= step * 2048 && InterlockedCompareExchange(&g_logStep, now / 2048 + 1, step) == step)
        ub::Log("heap: %d MB held, %u MB of addresses left", (int)now / 16, (unsigned)(RoomLeft() >> 20));
    return m;
}
static void ReportDoubleFree(void* b) { if (InterlockedIncrement(&g_doubleFree) == 1) ub::Log("heap: block %p was given back twice, ignored", b); }

// ---- pages. All of these run as the holder of `h`.
static void ReleasePage(Page* p) {
    void* base = nullptr;
    p->owner = nullptr;
    {
        Lock l;
        if (g_freePageCount < (g_low ? kMaxFreePagesLow : kMaxFreePages)) { p->next = g_freePages; g_freePages = p; ++g_freePageCount; }
        else base = ForgetLocked(p, kPageBytes);
    }
    if (base) VirtualFree(base, 0, MEM_RELEASE);
}
static void Emptied(Heap* h, Page* p) {
    // Start over at the bottom. The original gives an empty page back to Windows, so its next blocks are zero again. Ours are zeroed when handed out.
    if (p->bump > p->dirtyEnd) p->dirtyEnd = p->bump;
    p->bump = p->base;
    p->freeList = nullptr;
    Bin& b = h->bins[p->bin];
    if (h->keepSpare && (!b.spare || b.spare == p || b.spare->used)) { b.spare = p; return; }
    if (b.spare == p) b.spare = nullptr;
    Unlink(b.partial, p);
    ReleasePage(p);
}
inline void GiveBack(Heap* h, Page* p, void* block) {
    *(void**)block = p->freeList;
    p->freeList = block;
    if (p->full) { p->full = false; Link(h->bins[p->bin].partial, p); }
    if (--p->used == 0) Emptied(h, p);
}
static void Push(Page* p, void* block);
static void Drain(Heap* h) {
    void* b = InterlockedExchangePointer(&h->remote, nullptr);
    while (b) {
        void* next = *(void**)b;
        Page* p = g_map[(uintptr_t)b >> 16];
        if (p->owner == h) GiveBack(h, p, b); else Push(p, b);              // the page moved to another heap meanwhile: pass it on
        b = next;
    }
}
// A heap without a thread: whoever gives something back to it does the work, so its memory does not wait for a thread that may never come.
// Either this loop sees a block pushed meanwhile, or the one who pushed it sees Parked and comes here itself.
static void Service(Heap* h) {
    while (h->remote && InterlockedCompareExchange(&h->state, kBusy, kParked) == kParked) { Drain(h); InterlockedExchange(&h->state, kParked); }
}
static void Park(Heap* h) { InterlockedExchange(&h->state, kParked); Service(h); }
static void Push(Page* p, void* block) {
    Heap* o = p->owner;
    if (!o) { ReportDoubleFree(block); return; }
    for (;;) {
        void* old = o->remote;
        *(void**)block = old;
        if (InterlockedCompareExchangePointer(&o->remote, block, old) == old) break;   // the list is only ever taken whole, so no ABA
    }
    // From here on the page may be gone. The heap never is.
    if (o->state == kParked) Service(o);
}

inline void* Take(Page* p) {
    if (void* r = p->freeList) { p->freeList = *(void**)r; ++p->used; return r; }
    uint8_t* r = p->bump;
    if (r == p->bumpEnd) return nullptr;
    p->bump = r + p->blockBytes;
    ++p->used;
    if (r < p->dirtyEnd) Zero(r, p->blockBytes);
    return r;
}

// Pages left behind by threads that ended are used up first.
static Page* AdoptPage(Heap* h, uint32_t bin) {
    for (LONG i = 0, n = g_heapCount; i < n; ++i) {
        Heap* q = &g_heaps[i];
        if (q->state != kParked || (!q->bins[bin].partial && !q->remote)) continue;
        if (InterlockedCompareExchange(&q->state, kBusy, kParked) != kParked) continue;
        Drain(q);
        Page*& list = q->bins[bin].partial;
        Page* p;
        // Its last block may have gone out without anyone noticing that the page is full. Such a page is no use and stays here.
        while ((p = list) != nullptr && !p->freeList && p->bump == p->bumpEnd) { Unlink(list, p); p->full = true; }
        if (p) { Unlink(list, p); p->owner = h; }
        Park(q);
        if (p) return p;
    }
    return nullptr;
}
static Page* NewPage(Heap* h, uint32_t bin) {
    Page* p = AdoptPage(h, bin);
    if (p) { Link(h->bins[bin].partial, p); return p; }
    {
        Lock l;
        if ((p = g_freePages) != nullptr) { g_freePages = p->next; --g_freePageCount; }
    }
    if (!p) {
        uint8_t* m = FromWindows(kPageBytes);
        if (!m) return nullptr;
        {
            Lock l;
            if ((p = NewHeaderLocked()) != nullptr) { p->base = p->dirtyEnd = m; g_map[(uintptr_t)m >> 16] = p; }
        }
        if (!p) { InterlockedDecrement(&g_held); VirtualFree(m, 0, MEM_RELEASE); return nullptr; }
    }
    p->blockBytes = kBinBytes[bin];
    p->freeList = nullptr;
    p->bump = p->base;
    p->bumpEnd = p->base + kPageBytes / p->blockBytes * p->blockBytes;
    p->used = 0;
    p->bin = (uint16_t)bin;
    p->full = p->cached = false;
    p->owner = h;
    Link(h->bins[bin].partial, p);
    return p;
}

// ---- threads
static void WINAPI ThreadEnds(void* data) {
    // At process exit the other threads were killed wherever they stood. Leave everything as it is; this thread can go on using its heap.
    if (!data || (g_shuttingDown && g_shuttingDown())) return;
    auto* h = (Heap*)data;
    if (Mine() != h) return;                                                // not this thread's: a fiber being deleted
    TlsSetValue(g_tls, kNoHeap);                                            // whatever this thread still allocates comes from the original manager
    h->keepSpare = false;
    Drain(h);
    for (Bin& b : h->bins) if (Page* p = b.spare) { b.spare = nullptr; if (!p->used) { Unlink(b.partial, p); ReleasePage(p); } }
    Park(h);
}
static Heap* NewThread() {
    KeepLastError keep;
    Heap* h = nullptr;
    const LONG kinds[] = { kParked, kNever };                               // take over what an ended thread left before starting a new one
    for (LONG from : kinds)
        for (uint32_t i = 0; i < kMaxHeaps && !h; ++i)
            if (g_heaps[i].state == from && InterlockedCompareExchange(&g_heaps[i].state, kOwned, from) == from) h = &g_heaps[i];
    if (!h) { TlsSetValue(g_tls, kNoHeap); return nullptr; }
    for (LONG n = g_heapCount, want = (LONG)(h - g_heaps) + 1; n < want; n = g_heapCount) InterlockedCompareExchange(&g_heapCount, want, n);
    if (!FlsSetValue(g_fls, h)) { TlsSetValue(g_tls, kNoHeap); Park(h); return nullptr; }   // nobody would tell us when the thread ends
    h->keepSpare = true;
    TlsSetValue(g_tls, h);
    return h;
}

// ---- large blocks. The original takes them fresh from Windows every time, so callers may rely on zeros: a kept one is cleared before it is used again.
static void* MallocLarge(uint32_t size) {
    uint32_t mapped = (size + 0xFFFFu) & ~0xFFFFu, kind = mapped >> 16;
    if (mapped < size) return nullptr;
    Page* p = nullptr;
    if (kind <= kCachedKinds) {
        Lock l;
        for (uint32_t k = kind; !p && k <= kind + kind / 4 && k <= kCachedKinds; ++k)
            if ((p = g_largeCache[k]) != nullptr) { Unlink(g_largeCache[k], p); g_largeCacheBytes -= p->mapped; p->cached = false; }
    }
    if (p) memset(p->base, 0, p->dirtyBytes);
    else {
        uint8_t* m = FromWindows(mapped);
        if (!m) return nullptr;
        {
            Lock l;
            if ((p = NewHeaderLocked()) != nullptr) { p->base = m; p->mapped = mapped; p->bin = kLarge; g_map[(uintptr_t)m >> 16] = p; }
        }
        if (!p) { InterlockedExchangeAdd(&g_held, -(LONG)kind); VirtualFree(m, 0, MEM_RELEASE); return nullptr; }
    }
    p->blockBytes = p->dirtyBytes = size;
    p->osBytes = (size + 0xFFFu) & ~0xFFFu;
    return p->base;
}
static void FreeLarge(Page* p) {
    void* base = nullptr;
    {
        Lock l;
        if (p->cached) { ReportDoubleFree(p->base); return; }
        uint32_t kind = p->mapped >> 16;
        if (kind <= kCachedKinds && !g_low && g_largeCacheBytes + p->mapped <= kMaxLargeCache) {
            p->cached = true;
            Link(g_largeCache[kind], p);
            g_largeCacheBytes += p->mapped;
        } else base = ForgetLocked(p, p->mapped);
    }
    if (base) VirtualFree(base, 0, MEM_RELEASE);
}

// ---- the three entry points
static __declspec(noinline) void* MallocSlow(Heap* h, uint32_t bin) {
    if ((uintptr_t)h <= 1 && (h || (h = NewThread()) == nullptr)) return nullptr;
    if (h->remote) Drain(h);
    Page*& partial = h->bins[bin].partial;
    while (Page* p = partial) {
        if (void* r = Take(p)) return r;
        Unlink(partial, p);
        p->full = true;                                                     // on no list until one of its blocks comes back
    }
    if (Page* p = NewPage(h, bin)) return Take(p);
    // Windows has nothing left. A free block that is too big beats a crash, as long as it is aligned at least as well.
    const uint32_t step = kBinBytes[bin] & (0u - kBinBytes[bin]);
    for (uint32_t b = bin + 1; b < kBins; ++b) {
        if (kBinBytes[b] & (step - 1u)) continue;
        for (Page* p = h->bins[b].partial; p; p = p->next) if (void* r = Take(p)) return r;
    }
    return nullptr;
}
// Null means: let the original manager do it.
inline void* Malloc(uint32_t size, uint32_t align) {
    uint32_t bin = BinOf(size, align);
    if (bin >= kBins) return MallocLarge(size);
    Heap* h = Mine();
    if ((uintptr_t)h > 1) if (Page* p = h->bins[bin].partial) if (void* r = Take(p)) return r;
    return MallocSlow(h, bin);
}
// False: not ours.
inline bool Free(void* block) {
    Page* p = g_map[(uintptr_t)block >> 16];
    if (!p) return false;
    Heap *h = Mine(), *owner = p->owner;
    if (owner && owner == h) GiveBack(h, p, block);
    else if (p->bin == kLarge) FreeLarge(p);
    else Push(p, block);
    return true;
}
inline Page* PageOf(void* block) { return g_map[(uintptr_t)block >> 16]; }
// Same rules as the original: a small block stays while its size class fits, a large one while it is neither too small nor less than two thirds used.
inline bool Fits(Page* p, uint32_t count, uint32_t align) {
    if (p->bin != kLarge) return BinOf(count, align) == p->bin;
    if (count <= kMaxSmall || count > p->mapped || (uint64_t)count * 3 < (uint64_t)p->osBytes * 2) return false;
    if (count > p->dirtyBytes) p->dirtyBytes = count;
    if (count > p->osBytes) p->osBytes = (count + 0xFFFu) & ~0xFFFu;
    p->blockBytes = count;
    return true;
}

static bool Start() {
    InitializeCriticalSectionAndSpinCount(&g_lock, 4000);
    if (HMODULE nt = GetModuleHandleA("ntdll.dll")) g_shuttingDown = (BOOLEAN(NTAPI*)())GetProcAddress(nt, "RtlDllShutdownInProgress");
    g_tls = TlsAlloc();
    g_fls = FlsAlloc(ThreadEnds);
    if (g_tls >= 64 || g_fls == FLS_OUT_OF_INDEXES || !g_shuttingDown) return false;
    g_tlsAt = 0xE10 + g_tls * 4;
    TlsSetValue(g_tls, &g_lock);                                            // make sure that is really where the slot lives
    bool ok = Mine() == (Heap*)&g_lock;
    TlsSetValue(g_tls, nullptr);
    return ok;
}
} // namespace heap

// ---- FMallocThreadSafeProxy. The game calls it only through its vtable (0x1A95BC4), and nothing holds the manager behind it. Its other functions
// (statistics, heap check, physical memory) are empty in this build.
namespace {
void*(__fastcall* oMalloc)(void*, void*, uint32_t, uint32_t);
void*(__fastcall* oRealloc)(void*, void*, void*, uint32_t, uint32_t);
void(__fastcall* oFree)(void*, void*, void*);

void* __fastcall HookMalloc(void* self, void* edx, uint32_t size, uint32_t align) {
    if (void* r = heap::Malloc(size, align)) return r;
    return oMalloc(self, edx, size, align);
}
void __fastcall HookFree(void* self, void* edx, void* block) {
    if (block && !heap::Free(block)) oFree(self, edx, block);
}
void* __fastcall HookRealloc(void* self, void* edx, void* block, uint32_t count, uint32_t align) {
    if (!block) return HookMalloc(self, edx, count, align);
    heap::Page* p = heap::PageOf(block);
    if (!p) return oRealloc(self, edx, block, count, align);                // allocated by the original manager: stays there
    if (!count) { heap::Free(block); return nullptr; }
    if (heap::Fits(p, count, align)) return block;
    void* r = HookMalloc(self, edx, count, align);
    if (!r) return nullptr;                                                 // never hand our block to the original manager
    memcpy(r, block, p->blockBytes < count ? p->blockBytes : count);
    heap::Free(block);
    return r;
}

bool Early() {
    if (!ub::CfgBool("Core", "FastHeap", true)) { ub::Log("heap: off in settings"); return true; }
    if (!heap::Start()) { ub::Log("SKIP heap: no thread storage"); return false; }
    // In this order a hook that fails leaves a working game: no block of ours exists before Free knows about them.
    return ub::HookFn(0x409CB0, (void*)HookFree, (void**)&oFree, "\x55\x8B\xEC\x6A\xFF\x68\x38\x03\x8C\x01", 10, "memory Free")
        && ub::HookFn(0x409C30, (void*)HookRealloc, (void**)&oRealloc, "\x55\x8B\xEC\x6A\xFF\x68\x08\x03\x8C\x01", 10, "memory Realloc")
        && ub::HookFn(0x409BB0, (void*)HookMalloc, (void**)&oMalloc, "\x55\x8B\xEC\x6A\xFF\x68\xD8\x02\x8C\x01", 10, "memory Malloc");
}
} // namespace
UB_MODULE(heapModule, "Heap", Early, nullptr, nullptr, nullptr);
