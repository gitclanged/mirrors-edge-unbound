// Run fingerprinted x86 routines against small fixtures. No engine, device or game process.
#include "../src/render/less_work.cpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "game_file.h"

namespace {
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
struct Code {
    uint8_t* bytes;
    unsigned address, size;
    uint8_t* At(unsigned va) const { CHECK(va >= address && va < address + size); return bytes + (va - address); }
    void Replace(unsigned old, const void* ptr) {
        unsigned changes = 0;
        for (unsigned i = 0; i + 4 <= size; ++i) if (!memcmp(bytes + i, &old, 4)) {
            memcpy(bytes + i, &ptr, 4);
            ++changes;
        }
        CHECK(changes);
    }
    void Call(unsigned va, const void* target) {
        auto* p = At(va);
        CHECK(*p == 0xE8);
        const auto offset = uintptr_t(target) - uintptr_t(p + 5);
        memcpy(p + 1, &offset, 4);
    }
};
struct Stock {
    static constexpr unsigned capacity = 16384;
    uint8_t* memory = (uint8_t*)VirtualAlloc(nullptr, capacity, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    unsigned used = 0;
    FILE* file;
    Stock() {
        file = test_files::OpenGame();
        CHECK(file && memory);
    }
    Code Read(unsigned va, unsigned n, uint32_t hash, unsigned extra = 0) {
        Code part{memory + used, va, n + extra};
        used += (part.size + 15) & ~15u;
        CHECK(used <= capacity && !fseek(file, va - 0x400000, SEEK_SET));
        CHECK(fread(part.bytes, 1, n, file) == n && Matches(uintptr_t(part.bytes), n, hash));
        return part;
    }
    void Seal() {
        DWORD old;
        CHECK(VirtualProtect(memory, capacity, PAGE_EXECUTE_READ, &old));
        CHECK(FlushInstructionCache(GetCurrentProcess(), memory, used));
    }
    ~Stock() { fclose(file); VirtualFree(memory, 0, MEM_RELEASE); }
};
unsigned cookie;
template<class F>
void Measure(const char* label, int calls, F run) {
    double times[2][7];
    for (int i = 0; i < 7; ++i) for (int j = 0; j < 2; ++j) {
        int which = j ^ (i & 1);
        double begin = ub::Now();
        for (int k = 0; k < calls; ++k) run(which, k);
        times[which][i] = (ub::Now() - begin) * 1.e9 / calls;
    }
    for (auto& row : times) std::sort(row, row + 7);
    printf("%s (stubbed calls) %.2f -> %.2f ns\n", label, times[0][3], times[1][3]);
}

// Isolate the original branches leading to individual, grouped and no query.
// ESP+4C holds the compact primitive, EBX the view, EBP validity and ESI occlusion.
__declspec(naked) int __cdecl Route(void*, void*, void*, int, int) {
    __asm {
        push ebp
        push ebx
        push esi
        sub esp, 4Ch
        mov eax, [esp+60h]
        mov [esp+48h], eax
        mov ebx, [esp+64h]
        mov ebp, [esp+68h]
        mov esi, [esp+6Ch]
        call dword ptr [esp+5Ch]
        add esp, 4Ch
        pop esi
        pop ebx
        pop ebp
        ret
    }
}
void TestChance() {
    FrameClock clock{};
    CHECK(clock.Start(1, 1, 2, 3, 4, false) == 1);
    CHECK(clock.Start(1.001, 1, 2, 3, 4, false) == .062f); // repeated float timestamps
    CHECK(clock.Start(1.002, 1, 2, 3, 4, true) == 1);
    CHECK(clock.Start(1.003, 1, 2, 3, 4, false) == 1);
    CHECK(clock.Start(1.004, 1, 2, 3, 4, false) == .062f);
    CHECK(clock.Start(1.005, 7, 2, 3, 4, false) == 1);
    CHECK(clock.Start(1.006, 7, 8, 3, 4, false) == 1);
    CHECK(clock.Start(1.007, 7, 8, 0, 0, false) == 1);
    CHECK(clock.Start(20, 7, 8, 1, 2, false) == 1);
    CHECK(clock.Start(20.001, 7, 8, 2, 3, false) == .062f);
    CHECK(clock.Start(20.001, 7, 8, 3, 4, false) == 1);

    Stock stock;
    auto random = stock.Read(0x41C0C0, 0x33, 0xC4B4C289);
    uint8_t settings[0x368]{}, object[0x38]{};
    void* engine = settings;
    unsigned seed = 0, initialized = 1;
    ub::At<unsigned>(object, 0x34) = 1;
    ub::At<float>(engine, 0x364) = .125f;
    auto gate = [&](bool patch) {
        Code code = stock.Read(0x103B818, 0x5D, 0xA929D2BF, 64);
        code.Replace(0x2007FF0, &initialized);
        code.Replace(0x2007FEC, &seed);
        code.Replace(0x1FF8B20, &engine);
        code.Call(0x103B845, random.bytes);
        if (patch) {
            *code.At(0x103B850) = 0xE8;
            code.Call(0x103B850, (void*)Threshold);
            *code.At(0x103B855) = 0x90;
        }
        auto finish = [&](unsigned va, unsigned result) {
            uint8_t* p = code.At(va);
            p[0] = 0xB8;
            memcpy(p + 1, &result, 4);
            p[5] = 0xC3;
        };
        finish(0x103B85C, 1);
        finish(0x103B875, 0);
        finish(0x103B8A0, 2);
        return code.bytes;
    };
    void* before = gate(false);
    void* after = gate(true);
    stock.Seal();
    g_scaledView = &seed;
    g_scale = .1f;
    CHECK(Route(after, object, &seed, 1, 1) == 2 && Route(after, object, &seed, 0, 1) == 2);
    CHECK(Route(after, object, &seed, 0, 0) == 1);
    ub::At<unsigned>(object, 0x34) = 0;
    CHECK(Route(after, object, &seed, 1, 0) == 1 && seed == 0 && g_rolls == 0);
    ub::At<unsigned>(object, 0x34) = 1;
    for (int i = 0; i < 65536; ++i) {
        unsigned start = seed;
        int expected = Route(before, object, &seed, 1, 0);
        unsigned end = seed;
        seed = start;
        CHECK(Route(after, object, engine, 1, 0) == expected && seed == end); // secondary view
        seed = start;
        g_scale = 1;
        CHECK(Route(after, object, &seed, 1, 0) == expected && seed == end);
        g_scale = .1f;
    }
    // One full cycle of the low 23 bits used by this random stream.
    constexpr int samples = 1 << 23;
    for (int hz : {30, 62, 144, 620, 1000, 3968}) {
        clock = {};
        clock.Start(1, 1, 2, 3, 4, false);
        g_scale = clock.Start(1 + 1. / hz, 1, 2, 3, 4, false);
        int passed = 0;
        for (int i = 0; i < samples; ++i) passed += Route(after, object, &seed, 1, 0);
        CHECK(fabs(passed - samples * .125 * std::min(1., 62. / hz)) < 1.01);
        printf("%d Hz: %d of %d eligible draws passed\n", hz, passed, samples);
    }
    for (void* fn : {before, after}) {
        seed = 0;
        g_scale = .1f;
        int valid = 1, asked = 0;
        for (int i = 0; i < samples; ++i) {
            valid = Route(fn, object, &seed, valid, 0);
            asked += valid;
        }
        printf("620 Hz with forced retries: %d of %d queries\n", asked, samples);
        CHECK(fabs(double(asked) / samples - 1. / (2. - (fn == before ? .125 : .0125))) < .001);
    }
    Measure("one eligible chance", 1 << 18, [&](int which, int) {
        Route(which ? after : before, object, &seed, 1, 0);
    });
    CHECK(g_rolls > 0);
    g_scaledView = nullptr;
}

// Stock setup, UpdateRHI, ReleaseRHI, InitRHI, stream construction, declaration
// variants and draw binding. Stand in only for the RHI and resource registration.
struct Declaration { int count; uint8_t fields[16][5]; };
Declaration declarations[4];
int requests, bindings, pieces, ready = 1;
void** __cdecl Declare(void** out, uint8_t* elements) {
    Declaration& key = declarations[requests++ % 4];
    key.count = ub::At<int>(elements, 0x100);
    CHECK(key.count >= 1 && key.count <= 16);
    for (int i = 0; i < key.count; ++i) memcpy(key.fields[i], elements + 16 * i, 5);
    *out = &key;
    return out;
}
void __fastcall Reference(void*, void*, void*) {}
void __fastcall Bind(void*, void*, int slot, void*, int, int, int, int count) {
    CHECK(slot == bindings && count == pieces);
    ++bindings;
}
void __fastcall Empty(void*, void*) {}
RenderFn init, update;
void __fastcall Register(void* factory, void*) {
    if (!(ub::At<int>(factory, 0x10) & 1)) {
        if (ready) init(factory, nullptr);
        ub::At<int>(factory, 0x10) |= 1;
    }
}
void __fastcall TestMesh(void* factory, const Layout* data) { SetLayout(factory, *data, ready != 0, update); }
using Setup = void(__fastcall*)(void*, void*, int);
void TestDeclarations() {
    Stock stock;
    int supportsOverlap = 1;
    void* rhiSlots[128]{};
    rhiSlots[0x1AC / 4] = rhiSlots[0x1F8 / 4] = (void*)Reference;
    rhiSlots[0xB8 / 4] = (void*)Bind;
    void** slots = rhiSlots;
    void*** rhi = &slots;
    auto declaration = stock.Read(0xB34990, 0x39C, 0xE185CC02);
    declaration.Replace(0x1F78AA0, &cookie);
    declaration.Replace(0x1F67618, &supportsOverlap);
    declaration.Replace(0x1FF8AF0, &rhi);
    for (auto va : {0xB34A04, 0xB34ACF, 0xB34BC6, 0xB34CA5}) declaration.Call(va, (void*)Declare);
    auto release = stock.Read(0xB347F0, 0xBA, 0x065F4A1D);
    release.Replace(0x1FF8AF0, &rhi);
    auto bind = stock.Read(0xB34240, 0x51, 0x14EBE9B6);
    bind.Replace(0x1FF8AF0, &rhi);
    auto component = stock.Read(0xB348B0, 0x6D, 0x891782D5);
    component.Call(0xB348E8, stock.Read(0xB346E0, 0x6B, 0xE246DF2A).bytes);
    auto build = stock.Read(0x109D5A0, 0x334, 0x7A1BA098);
    for (auto va : {0x109D5C9, 0x109D646, 0x109D6B5, 0x109D70D, 0x109D764, 0x109D7BC, 0x109D814, 0x109D86C})
        build.Call(va, component.bytes);
    build.Call(0x109D8C4, declaration.bytes);
    init = (RenderFn)build.bytes;
    auto refresh = stock.Read(0xB802B0, 0x37, 0x929863F4);
    refresh.Replace(0x1FFD9D0, &ready);
    update = (RenderFn)refresh.bytes;
    auto construct = stock.Read(0xD8C090, 0x86, 0xB56E7E9E);
    construct.Call(0xD8C093, stock.Read(0xB33E10, 0x1C, 0xCBA0D2F9).bytes);
    auto setup = [&](bool patch) {
        auto code = stock.Read(0xD95E50, 0x199, 0x776D74E3);
        code.Call(0xD95E75, construct.bytes);
        if (patch) memcpy(code.At(0xD95FC9), "\x8B\xC8\x8B\xD6", 4);
        code.Call(0xD95FCD, patch ? (void*)TestMesh : (void*)update);
        return (Setup)code.bytes;
    };
    Setup f[] = {setup(false), setup(true)};
    stock.Seal();

    void* factorySlots[] = {nullptr, (void*)Empty, (void*)Empty, build.bytes, release.bytes, (void*)Register};
    void* vbSlots[] = {nullptr, nullptr, nullptr, nullptr, nullptr, (void*)Empty};
    uint8_t emitters[2][0xA8]{}, factories[2][0x230]{}, instance[2][0x18]{}, mesh[0x40]{}, lod[0x84]{};
    void* lodPtr = lod;
    ub::At<void*>(mesh, 0x3C) = &lodPtr;
    ub::At<int>(lod, 0x24) = 24;
    ub::At<int>(lod, 0x50) = 12;
    ub::At<int>(lod, 0x80) = 45;
    for (int i = 0; i < 2; ++i) {
        ub::At<void*>(factories[i], 0) = factorySlots;
        ub::At<void*>(instance[i], 0) = vbSlots;
        ub::At<void*>(emitters[i], 0x8C) = mesh;
        ub::At<void*>(emitters[i], 0xA0) = instance[i];
    }
    Declaration last[4]{};
    auto compare = [&](int emitter, int count, bool reuse) {
        auto* e = emitters[emitter];
        Declaration reference[4];
        for (int i = 0; i < 2; ++i) {
            ub::At<void*>(e, 0xA4) = factories[i];
            requests = 0;
            f[i](e, nullptr, count);
            CHECK(requests == ((!ready || (i && reuse)) ? 0 : 4));
            if (!ready) continue;
            if (!i) memcpy(reference, declarations, sizeof reference);
            else {
                if (!reuse) memcpy(last, declarations, sizeof last);
                CHECK(!memcmp(reference, last, sizeof last));
            }
            bindings = 0;
            pieces = count;
            ((RenderFn)bind.bytes)(factories[i], nullptr);
            CHECK(bindings == 3 && ub::At<int>(factories[i], 0x1CC) == count);
        }
        CHECK(!memcmp(factories[0], factories[1], 0x1B0));
        CHECK(SameLayout(ub::At<Layout>(factories[0], 0x1C0), ub::At<Layout>(factories[1], 0x1C0)));
        CHECK(!memcmp(factories[1] + 0x1B0, factories[1] + 0x1C0, 16) || !ready);
    };
    compare(0, 10, false);
    compare(0, 10, true);
    compare(0, 47, true);
    compare(1, 47, false);
    compare(0, 47, false);
    for (unsigned off : {0x24, 0x2C, 0x50, 0x80}) { ++lod[off]; compare(0, 1, false); }
    for (unsigned i = 0; i < sizeof(Layout); ++i) {
        Layout a{}, b{};
        reinterpret_cast<uint8_t*>(&b)[i] = 1;
        CHECK(SameLayout(a, b) == (i == 3 || (i >= 12 && i < 16) || (i >= 16 && (i - 16) % 12 == 7)));
    }
    for (auto& factory : factories) ((RenderFn)release.bytes)(factory, nullptr);
    ready = 0;
    compare(1, 99, false);
    ready = 1;
    compare(1, 99, false);
    compare(1, 3, true);
    for (auto& factory : factories) {
        ((RenderFn)release.bytes)(factory, nullptr);
        init(factory, nullptr); // device recreated from the resident layout
    }
    compare(1, 11, true);
    for (unsigned off : {0x19C, 0x1A4, 0x1A8, 0x1AC}) {
        ub::At<void*>(factories[1], off) = nullptr;
        compare(1, 7, false);
    }
    Measure("one mesh setup", 20000, [&](int which, int i) {
        ub::At<void*>(emitters[1], 0xA4) = factories[which];
        f[which](emitters[1], nullptr, 1 + (i & 63));
    });
    CHECK(g_reused.Get() >= 7 * 20000 && g_stock.Get() > 0);
}

// The stock finish loop runs with its original dual iterator. Substitute a cheap
// array indexed by owner ID for the engine hash map. Both sides publish through
// the game's actual setter, including its lock and virtual deleting destructor.
constexpr int slots = 1024, actors = 128;
struct Records {
    uint8_t info[slots][0xAC], component[slots][0x1B4], owner[actors][0xAC], light[16][0x60];
} records, start, reference;
bool member[actors];
int visits;
unsigned trace;
int __fastcall Occluded(void*, void*, void* component, float stamp) {
    CHECK(stamp == 21.f);
    unsigned id = ub::At<unsigned>(component, 0);
    CHECK(ub::At<float>(records.info[id], 0xA4) == 10.f);
    ++visits;
    trace = (trace ^ id) * 16777619u;
    return id % 7 == 0;
}
struct Map final {
    void* items;
    uint8_t padding[56];
    virtual ~Map() = default;
    virtual int Contains(void* owner) const { return member[ub::At<unsigned>(owner, 0)]; }
};
static_assert(sizeof(Map) == 64);
void* __fastcall Allocate(void*, void*, int size, int) {
    CHECK(size == sizeof(Map));
    return ::operator new(sizeof(Map));
}
void __fastcall Construct(void* map, void*) {
    auto* self = new ((char*)map - 4) Map;
    self->items = map;
    memset(member, 0, sizeof member);
}
int* __fastcall FindOwner(void*, void*, int* out, void* owner) {
    *out = member[ub::At<unsigned>(owner, 0)] ? 0 : -1;
    return out;
}
int* __fastcall AddOwner(void*, void*, int* out, void** pair) {
    CHECK(pair[1] == (void*)1);
    member[ub::At<unsigned>(pair[0], 0)] = true;
    *out = 0;
    return out;
}
struct Lock { void* vtable; CRITICAL_SECTION cs; };
struct History { void* list; Lock* lock; };
void TestActors() {
    Stock stock;
    auto enter = &EnterCriticalSection;
    auto attempt = &TryEnterCriticalSection;
    auto leave = &LeaveCriticalSection;
    Code get = stock.Read(0xBBFF20, 0x7E, 0x3278A3F4);
    Code set = stock.Read(0xBBFFA0, 0x78, 0x11BFB89C);
    for (Code code : {get, set}) {
        code.Replace(0x1F78AA0, &cookie);
        code.Replace(0x1A8B144, &enter);
        code.Replace(0x1A8B148, &attempt);
        code.Replace(0x1A8B14C, &leave);
    }
    oLookup = (LookupFn)get.bytes;
    auto publish = (PublishFn)set.bytes;
    auto dual = stock.Read(0xCDC180, 0xD9, 0x660C1C11);
    auto finish = stock.Read(0xCE67A0, 0x3C9, 0x84FD24AD);
    void* heapSlots[] = {nullptr, (void*)Allocate};
    void** table = heapSlots;
    void*** heap = &table;
    const float epsilon = 1.e-5f;
    finish.Replace(0x2018708, &heap);
    finish.Replace(0x1AF7A48, &epsilon);
    finish.Replace(0x1F78AA0, &cookie);
    finish.Call(0xCE685F, (void*)Construct);
    finish.Call(0xCE69B8, dual.bytes);
    finish.Call(0xCE6AEA, dual.bytes);
    finish.Call(0xCE6A26, (void*)Occluded);
    finish.Call(0xCE6A5D, (void*)FindOwner);
    finish.Call(0xCE6A92, (void*)AddOwner);
    finish.Call(0xCE6B12, set.bytes);
    oFinish = (RenderFn)finish.bytes;
    stock.Seal();

    uint8_t renderer[0x4C]{}, scene[0xE4C]{}, view[0x790]{}, state[12]{};
    uint8_t entries[slots][0x38]{};
    Lock lock{};
    InitializeCriticalSection(&lock.cs);
    History history{nullptr, &lock};
    ub::At<void*>(renderer, 0) = scene;
    ub::At<float>(renderer, 0x20) = 10;
    ub::At<float>(renderer, 0x24) = .25f;
    ub::At<float>(renderer, 0x28) = 21;
    ub::At<void*>(renderer, 0x44) = view;
    int& views = ub::At<int>(renderer, 0x48);
    views = 1;
    ub::At<void*>(view, 0x10) = &history;
    ub::At<void*>(scene, 0xE18) = entries;
    Bits& live = ub::At<Bits>(scene, 0xE30);
    Bits& shown = ub::At<Bits>(view, 0x26C);
    unsigned a[slots / 32], b[slots / 32];
    unsigned seed = 83;
    auto random = [&] { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; };
    for (unsigned i = 0; i < actors; ++i) ub::At<unsigned>(records.owner[i], 0) = i;
    const float old[] = {0, 10, 9.75f, 9.75f - epsilon, 9.75f - epsilon * 2, NAN};
    for (int i = 0; i < slots; ++i) {
        ub::At<void*>(entries[i], 0) = records.info[i];
        ub::At<void*>(entries[i], 8) = records.component[i];
        ub::At<unsigned>(records.component[i], 0) = i;
        ub::At<float>(records.info[i], 0xA4) = old[i % 6];
        if (i % 5) ub::At<void*>(records.info[i], 0x10) = records.owner[i % actors];
        if (i % 3) ub::At<void*>(records.info[i], 0x60) = records.light[i % 16];
    }
    start = records;
    for (int n : {0, 1, 31, 32, 33, 127, 128, 129, 257, 1023, slots}) {
        for (int mode = 0; mode < 16; ++mode) {
            live.count = shown.count = n;
            live.heap = n > 128 || (mode & 1) ? a : nullptr;
            shown.heap = n > 128 || (mode & 2) ? b : nullptr;
            ub::At<void*>(view, 4) = mode & 4 ? state : nullptr;
            for (int k = 0; k < (n + 31) / 32 || k == 0; ++k) {
                (live.heap ? a : live.local)[k] = mode & 8 ? random() : ~0u;
                (shown.heap ? b : shown.local)[k] = mode & 8 ? random() : ~0u;
            }
            records = start;
            visits = trace = 0;
            oFinish(renderer, nullptr);
            reference = records;
            const unsigned previous = trace;
            const int count = visits;
            records = start;
            visits = trace = 0;
            CHECK(FinishView(renderer, Occluded, publish));
            CHECK(visits == count && previous == trace && !memcmp(&reference, &records, sizeof records));
            for (int id = 0; id < actors; ++id)
                CHECK(Lookup(&history, nullptr, records.owner[id]) == int(member[id]));
            CHECK(g_requested.load() && !FinishView(renderer, Occluded, publish));
            g_requested.store(false); // start an independent trial
        }
    }
    printf("176 view comparisons: all timestamps, traversal order and first-reader answers matched\n");
    Measure("1024 slots, mixed visibility", 1536, [&](int which, int) {
        if (which) CHECK(FinishView(renderer, Occluded, publish));
        else oFinish(renderer, nullptr);
    });
    views = 2;
    CHECK(!FinishView(renderer, Occluded, publish));
    views = 1;
    ub::At<int>(state, 8) = 1;
    CHECK(!FinishView(renderer, Occluded, publish));
    ub::At<int>(state, 8) = 0;
    publish(&history, nullptr, nullptr);
    ub::At<void*>(view, 0x10) = nullptr;
    CHECK(FinishView(renderer, Occluded, publish));
    ub::At<void*>(view, 0x10) = &history;
    CHECK(!Lookup(&history, nullptr, records.owner[0]) && g_requested.load());
    Finish(renderer, nullptr);
    Finish(renderer, nullptr);
    CHECK(g_fallback.Get() == 2 && !g_walks.Get());
    publish(&history, nullptr, nullptr);
    DeleteCriticalSection(&lock.cs);
}
} // namespace

int main() {
    TestChance();
    TestDeclarations();
    TestActors();
    return 0;
}
