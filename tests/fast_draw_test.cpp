// Offline x86 differential tests. Only the named, fingerprinted routines
// are read into private memory. No image load, game startup or D3D device.
#include "../src/render/fast_draw.cpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include "game_file.h"
#include <cstring>

namespace ub {
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { return true; }
void Log(const char*, ...) {}
ModuleReg::ModuleReg(Module*) {}
}
namespace {
constexpr int trials = 1 << 20;
uint32_t Random() {
    static uint32_t x = 0x31415926u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

// In this build .text starts at both RVA and file offset 1000h.
struct Stock {
    FILE* file;
    uint8_t* block;
    unsigned used = 0;
    Stock() {
        file = test_files::OpenGame();
        block = (uint8_t*)VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        CHECK(file && block);
    }
    uint8_t* Read(unsigned address, unsigned length, unsigned expected) {
        auto* p = block + used;
        used += (length + 16) & ~15u;
        CHECK(used <= 8192 && !fseek(file, address - 0x400000, SEEK_SET));
        CHECK(fread(p, 1, length, file) == length);
        CHECK(Matches(uintptr_t(p), length, expected));
        return p;
    }
    void Seal() {
        DWORD old;
        CHECK(VirtualProtect(block, 8192, PAGE_EXECUTE_READ, &old));
        CHECK(FlushInstructionCache(GetCurrentProcess(), block, 8192));
        fclose(file);
    }
    ~Stock() { VirtualFree(block, 0, MEM_RELEASE); }
};
void Redirect(uint8_t* call, const void* fn) {
    CHECK(*call == 0xE8);
    auto delta = uintptr_t(fn) - uintptr_t(call + 5);
    memcpy(call + 1, &delta, 4);
}

// Median of interleaved rounds, including the same harness cost on each side.
volatile uint32_t sink;
template<class F, class Run>
void Time(const char* name, int calls, F before, F after, Run run) {
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    auto measure = [&](F fn) {
        LARGE_INTEGER start, end;
        QueryPerformanceCounter(&start);
        sink = run(fn);
        QueryPerformanceCounter(&end);
        return double(end.QuadPart - start.QuadPart) * 1e9 / double(freq.QuadPart) / calls;
    };
    double a[7], b[7];
    for (int i = 0; i < 7; ++i) {
        if (i & 1) { b[i] = measure(after); a[i] = measure(before); }
        else { a[i] = measure(before); b[i] = measure(after); }
    }
    std::sort(a, a + 7); std::sort(b, b + 7);
    printf("%-28s %8.3f -> %8.3f ns/call\n", name, a[3], b[3]);
}

using Step = decltype(&Next);
struct Registers { unsigned eax, edx; Iterator* ecx; };
__declspec(noinline) void Observe(Step step, Iterator* it, Registers* output) {
    __asm {
        mov ecx, it
        call step
        mov esi, output
        mov [esi], eax
        mov [esi+4], edx
        mov [esi+8], ecx
    }
}
void TestIterator(Step stock) {
    uint32_t words[32];
    Bits bits{};
    for (int i = 0; i < trials; ++i) {
        bits.heap = Random() & 1 ? words : nullptr;
        int n = bits.heap ? 32 : 4;
        bits.count = Random() % (32 * n + 1);
        auto p = bits.heap ? words : bits.local;
        for (int j = 0; j < n; ++j)
            p[j] = (i & 3) == 0 ? 0 : (i & 3) == 1 ? 1u << (Random() & 31) : Random();
        unsigned start = Random() % (1 + (bits.count ? (bits.count - 1) / 32 : 0));
        Iterator a{Random(), start, &bits, i & 4 ? Random() : ~0u, Random(), Random()}, b = a;
        Registers old{}, now{};
        Observe(stock, &a, &old); Observe(Next, &b, &now);
        CHECK(!memcmp(&a, &b, sizeof(a)) && old.eax == now.eax && old.edx == now.edx);
        CHECK(old.ecx == &a && now.ecx == &b);
    }
    bits.heap = words;
    bits.count = 1024;
    for (auto& w : words) w = Random();
    Time("403600 mixed bit walk", trials, stock, Next, [&](Step fn) {
        Iterator it{1, 0, &bits, ~0u};
        unsigned sum = 0;
        for (int i = 0; i < trials; ++i) {
            fn(&it);
            sum += it.index;
            if (it.index >= 1024) it = {1, 0, &bits, ~0u};
            else it.mask &= ~it.bit;
        }
        return sum;
    });
}

struct Event { void* list; void* group; void* item; int bound; };
struct Trace { Event events[256]; int count; };
void __fastcall Record(List* list, void*, void* view, void* item, void* group, int* bound) {
    Trace& t = *(Trace*)view;
    CHECK(t.count < 256);
    t.events[t.count++] = {list, group, item, *bound};
    *bound = 1;
}
using Pass = decltype(&BasePass);
template<int Offset, int Stride> void TestDraw(Pass stock, Pass fast, const char* name) {
    alignas(16) uint8_t groups[2][112]{}, items[2][128 * Stride]{};
    void* ptrs[] = {groups[0], groups[1]};
    uint32_t words[2][4], flags[4];
    List list{ptrs};
    Bits visible{};
    visible.count = 128;
    for (int j = 0; j < 2; ++j) ub::At<void*>(ptrs[j], Offset) = items[j];
    for (int i = 0; i < trials; ++i) {
        list.count = i % 17 ? 1 + (i & 1) : 0;
        visible.heap = i & 2 ? flags : nullptr;
        for (int k = 0; k < 4; ++k)
            (visible.heap ? flags : visible.local)[k] = i % 7 ? Random() : i & 1 ? 0 : ~0u;
        for (int j = 0; j < list.count; ++j) {
            Bits& bits = ub::At<Bits>(ptrs[j], Offset + 24);
            bits.count = Random() % 129;
            bits.heap = i & 4 ? words[j] : nullptr;
            for (int k = 0; k < 4; ++k)
                (bits.heap ? bits.heap : bits.local)[k] = i % 11 ? Random() : i & 1 ? 0 : ~0u;
            for (int k = 0; k < bits.count; ++k) ub::At<int>(items[j], k * Stride) = Random() & 127;
        }
        Trace a, b;
        a.count = b.count = 0;
        int result = stock(&list, nullptr, &a, &visible);
        CHECK(result == fast(&list, nullptr, &b, &visible));
        CHECK(a.count == b.count && !memcmp(a.events, b.events, a.count * sizeof(Event)));
    }
    list.count = 2;
    visible.heap = flags;
    for (auto& flag : flags) flag = 0x11111111;
    for (auto ptr : ptrs) {
        Bits& bits = ub::At<Bits>(ptr, Offset + 24);
        bits.count = 32; bits.heap = nullptr; bits.local[0] = 0xFDF7F7FF;
        auto* data = ub::At<uint8_t*>(ptr, Offset);
        for (int k = 0; k < 32; ++k) ub::At<int>(data, k * Stride) = k;
    }
    // Draw walks have no clock. Replay a moving visibility mask for one
    // second and compare at all common instants with the stock 62 Hz trace.
    auto frame = [&](Pass fn, int tick, int hz, Trace& t) {
        flags[0] = _rotl(0xF0390001u, tick * 32 / hz);
        t.count = 0;
        return fn(&list, nullptr, &t, &visible);
    };
    for (int hz : {31, 62, 124, 496, 992, 3968}) {
        Trace a, b;
        for (int i = 0; i <= hz; ++i) {
            int result = frame(fast, i, hz, b);
            if ((i * 62) % hz) continue;
            CHECK(result == frame(stock, i * 62 / hz, 62, a));
            CHECK(a.count == b.count && !memcmp(a.events, b.events, a.count * sizeof(Event)));
        }
    }
    flags[0] = 0x11111111;
    Time(name, trials / 8, stock, fast, [&](Pass fn) {
        Trace t;
        unsigned sum = 0;
        for (int i = 0; i < trials / 8; ++i) {
            t.count = 0;
            sum += fn(&list, nullptr, &t, &visible);
            sum += t.count;
        }
        return sum;
    });
}

using Affects = int(__fastcall*)(const Light*, void*, LightWalk*);
int __fastcall Accept(void*, void*, void*) { return 1; }
void TestLights(Step stock, Affects affects) {
    alignas(16) Light lights[64]{};
    const Light* data = lights;
    uintptr_t vtable[] = {0, 0, uintptr_t(Accept)};
    auto object = vtable;
    for (auto& light : lights) light.info[0] = uintptr_t(&object);
    Bits bits{};
    LightWalk walk{};
    walk.lights = &data;
    walk.it = {1, 0, &bits, ~0u};
    auto filter = [&](LightWalk& w, Step fn) {
        for (;;) {
            fn(&w.it);
            if (w.it.index >= unsigned(bits.count) || affects(data + w.it.index, nullptr, &w)) return;
            w.it.mask &= ~w.it.bit;
        }
    };
    auto number = []() {
        uint32_t raw = Random();
        float f;
        memcpy(&f, &raw, sizeof(f));
        return raw & 1 ? f : float(int(raw % 41) - 20);
    };
    for (int i = 0; i < trials; ++i) {
        bits.count = Random() % 65;
        bits.local[0] = Random(); bits.local[1] = Random();
        for (float& f : walk.center) f = number();
        walk.radius = number();
        for (int j = 0; j < bits.count; ++j) {
            for (float& f : lights[j].sphere) f = number();
            if (!(i & 15)) {
                walk.center[0] = walk.center[1] = walk.center[2] = 0;
                walk.radius = 2;
                auto& s = lights[j].sphere;
                s[0] = 3; s[1] = 4; s[2] = 0; s[3] = (i & 16) ? 3.0f : 2.999999f;
            }
        }
        LightWalk a = walk, b = walk;
        for (;;) {
            filter(a, stock);
            NextLight(&b.it);
            CHECK(!memcmp(&a.it, &b.it, sizeof(Iterator)));
            if (a.it.index >= unsigned(bits.count)) break;
            a.it.mask &= ~a.it.bit; b.it.mask &= ~b.it.bit;
        }
    }
    bits.count = 64;
    bits.local[0] = bits.local[1] = ~0u;
    for (float& f : walk.center) f = 0;
    walk.radius = 2;
    for (int nearCount : {4, 64}) {
        for (int i = 0; i < 64; ++i) {
            auto& s = lights[i].sphere;
            s[0] = i < nearCount ? 1.0f : 100.0f; s[1] = s[2] = 0; s[3] = 1;
        }
        Time(nearCount == 4 ? "101EB10 4/64 near" : "101EB10 64/64 near", trials / 16, (void*)stock, (void*)NextLight, [&](void* fn) {
            unsigned sum = 0;
            for (int i = 0; i < trials / 16; ++i) {
                LightWalk w = walk;
                for (;;) {
                    ((decltype(&NextLight))fn)(&w.it);
                    if (w.it.index >= unsigned(bits.count)) break;
                    sum += affects(data + w.it.index, nullptr, &w);
                    w.it.mask &= ~w.it.bit;
                }
            }
            return sum;
        });
    }
}

using Lookup = decltype(&FindHistory);
void TestHistory(Lookup stock) {
    int heads[1024];
    History records[1024]{};
    Map<History> map{records, {}, heads, 1024};
    for (int i = 0; i < trials; ++i) {
        uint32_t key = i % 31 ? Random() : 0;
        map.size = 1u << (Random() % 11);
        map.heads = i % 53 ? heads : nullptr;
        std::fill_n(heads, map.size, -1);
        unsigned bucket = HistoryHash(key) & (map.size - 1);
        int length = Random() % 12;
        for (int j = 0; j < length; ++j) {
            records[j].next = heads[bucket];
            records[j].key = Random() % 3 ? Random() : key;
            heads[bucket] = j;
        }
        int a = -2, b = -3;
        CHECK(stock(&map, nullptr, &a, key) == &a && FindHistory(&map, nullptr, &b, key) == &b && a == b);
        heads[bucket] = -1;
        CHECK(FindHistory(&map, nullptr, &b, key) == &b && b == -1);
    }
    map.heads = heads; map.size = 1024;
    std::fill_n(heads, 1024, -1);
    for (int i = 0; i < 1024; ++i) {
        records[i].key = Random() & ~15u;
        int& head = heads[HistoryHash(records[i].key) & 1023];
        records[i].next = head; head = i;
    }
    for (bool cold : {false, true}) {
        Time(cold ? "1039860 changing keys" : "1039860 repeated keys", trials, stock, FindHistory, [&](Lookup fn) {
            unsigned sum = 0;
            for (int i = 0; i < trials; ++i) {
                int out;
                fn(&map, nullptr, &out, cold ? i * 16u : records[i & 1023].key);
                sum += out;
            }
            return sum;
        });
    }
}

// Recreate just the stack slots used by the triangle loop. CALL puts the
// test return address at +0. Both exits reach a RET at the end of the block.
__declspec(naked) void __cdecl Invoke(void* code, void* model, void* lod, void* indices, void* flags) {
    __asm {
        push ebp
        mov ebp, esp
        push esi
        push edi
        push ebx
        sub esp, 400h
        mov ebx, [ebp+16]
        mov edi, [ebp+12]
        mov [esp+10h], edi
        mov dword ptr [esp+14h], 0
        mov eax, [ebp+20]
        mov [esp+4Ch], eax
        mov eax, [ebp+24]
        mov [esp+0B4h], eax
        call dword ptr [ebp+8]
        cmp edi, [ebp+12]
        jne badLoopRegisters
        cmp ebx, [ebp+16]
        jne badLoopRegisters
        add esp, 400h
        pop ebx
        pop edi
        pop esi
        pop ebp
        ret
    badLoopRegisters:
        int 3
    }
}
void TestFaces(void* stock) {
    uint32_t model[20]{}, mesh[160]{}, data[40]{}, lod[36]{};
    int heads[32], src[96], parents[64];
    static uint32_t vertices[0x10001];
    Face faces[32]{};
    auto& map = ub::At<Map<Face>>(mesh, 0x208);
    ub::At<void*>(model, 0x24) = mesh;
    ub::At<void*>(model, 0x40) = data;
    ub::At<void*>(mesh, 0x15C) = vertices;
    ub::At<void*>(data, 0x7C) = src;
    ub::At<void*>(data, 0x8C) = parents;
    map.items = faces;
    struct Output { uint32_t index[96]; uint8_t seen[96]; } a, b;
    for (int i = 0; i <= trials; ++i) {
        int count = i == trials ? 32 : 1 + Random() % 6;
        bool wide = i % 101 == 0;
        int split = i == trials ? 48 : wide ? 0x10001 : 1 + Random() % 64;
        ub::At<int>(mesh, 0x160) = split;
        ub::At<int>(data, 0x80) = 3 * count;
        ub::At<unsigned>(lod, 0x84) = Random();
        map.heads = i % 17 ? heads : nullptr;
        map.size = i == trials ? 32 : 1u << (Random() % 6);
        std::fill_n(heads, 32, -1);
        for (int j = 0; j < 64; ++j) {
            vertices[j] = Random();
            parents[j] = j ? Random() % j : 0;
        }
        for (int j = 0; j < count; ++j) {
            int r[3];
            for (int k = 0; k < 3; ++k) {
                int x = wide && k == i % 3 ? 0x10000 : Random() % 64;
                src[3 * j + k] = x;
                while (x >= split) x = parents[x];
                r[k] = x;
            }
            int order = Random() % 3;
            uint64_t key = 0;
            for (int k = 0; k < 3; ++k) key = key * 65536 + r[(order + k) % 3];
            if (Random() % 4 == 0) ++key;
            uint32_t lo = uint32_t(key), hi = uint32_t(key >> 32);
            int& head = heads[(lo + hi * 23) % map.size];
            faces[j] = {lo, hi, int(Random() % count) * 3, head, 0};
            head = j;
        }
        memset(&a, 0xCC, sizeof(a)); b = a;
        Invoke(stock, model, lod, a.index, a.seen);
        Invoke((void*)FaceLoop, model, lod, b.index, b.seen);
        CHECK(!memcmp(&a, &b, sizeof(a)));
    }
    Time("1090D40 32 triangles", trials / 16, stock, (void*)FaceLoop, [&](void* fn) {
        for (int i = 0; i < trials / 16; ++i) Invoke(fn, model, lod, a.index, a.seen);
        return a.index[0];
    });
}

using Sum = decltype(&Checksum);
void TestCrc(Sum stock) {
    CHECK(Checksum((const uint8_t*)"123456789", 9, 0) == 0xFC891918u);
    uint8_t bytes[8192];
    for (auto& b : bytes) b = uint8_t(Random());
    for (int i = 0; i < trials; ++i) {
        int size = i % 127 ? int(Random() % 128) - 2 : 4000;
        auto p = bytes + (Random() & 31);
        uint32_t seed = i % 3 ? Random() : 0;
        p[0] = uint8_t(i);
        CHECK(stock(p, size, seed) == Checksum(p, size, seed));
    }
    Time("10DC4D0 16 bytes", trials, stock, Checksum, [&](Sum fn) {
        unsigned sum = 0;
        for (int i = 0; i < trials; ++i) sum += fn(bytes + (i & 2047), 16, 0);
        return sum;
    });
}
} // namespace

int main() {
    Stock code;
    auto next = code.Read(0x403600, 0xBC, 0x9F0A1866);
    auto base = code.Read(0xCE4E70, 0x132, 0xDC2B6E6E);
    auto depth = code.Read(0xCE0A20, 0x131, 0xB493FD4B);
    for (auto p : {base, depth}) Redirect(p + 0x5B, next);
    Redirect(base + 0xF4, next); Redirect(depth + 0xF3, next);
    Redirect(base + 0xD9, (void*)Record); Redirect(depth + 0xD8, (void*)Record);
    drawBase = drawDepth = Record;
    auto lookup = code.Read(0x1039860, 0x65, 0xF3DCBE98);
    auto affects = code.Read(0x103DCF0, 0x7F, 0xC1FD05A8);
    code.Read(0x101EB10, 0x3CF, 0x2C4D698B);
    code.Read(0x103DD70, 0x17B, 0x4A3A1D08);
    Redirect(lookup + 0x13, code.Read(0xBCC940, 0x73, 0x40058900));
    auto remap = code.Read(0x1090D40, 0x2F5, 0xFF50A02E);
    auto find = code.Read(0xDA71B0, 0x68, 0x872A149B);
    auto multiply = code.Read(0x13119D0, 0x34, 0x0A64C8CF);
    for (int off : {0xF8, 0x10C, 0x166, 0x182, 0x1CE, 0x1E5}) Redirect(remap + off, multiply);
    for (int off : {0x130, 0x19B, 0x204}) Redirect(remap + off, find);
    remap[0x2F5] = 0xC3;
    faceExit = uintptr_t(remap + 0x2F5);
    auto sum = code.Read(0x10DC4D0, 0x39, 0x0FEE0CA3);
    auto table = crc.row[0];
    memcpy(sum + 0x28, &table, 4);
    uint8_t* more[6];
    for (int i = 0; i < 6; ++i) {
        static const struct { unsigned at, length, print; } lists[6] = { {0xCE4AB0, 0x131, 0x8124869E}, {0xCE4BF0, 0x132, 0xF92F5C78}, {0xCE4D30, 0x132, 0x8380F675},
            {0xCE4FB0, 0x132, 0x690F03F6}, {0x107F430, 0x131, 0xC2CEA02B}, {0xCE0B60, 0x131, 0x98EB2550} };
        auto p = more[i] = code.Read(lists[i].at, lists[i].length, lists[i].print);
        const int late = lists[i].length == 0x132;                      // stride 160 needs one more byte
        Redirect(p + 0x5B, next); Redirect(p + 0xF3 + late, next); Redirect(p + 0xD8 + late, (void*)Record);
        drawMore[i] = Record;
    }
    code.Seal();
    TestIterator((Step)next);
    TestDraw<0x30, 160>((Pass)base, BasePass, "CE4E70 2 groups");
    TestDraw<0x18, 16>((Pass)depth, DepthPass, "CE0A20 2 groups");
    TestDraw<0x28, 16>((Pass)more[0], MorePass<0, 0x28, 16>, "CE4AB0 2 groups");
    TestDraw<0x28, 160>((Pass)more[1], MorePass<1, 0x28, 160>, "CE4BF0 2 groups");
    TestDraw<0x28, 160>((Pass)more[2], MorePass<2, 0x28, 160>, "CE4D30 2 groups");
    TestDraw<0x28, 160>((Pass)more[3], MorePass<3, 0x28, 160>, "CE4FB0 2 groups");
    TestDraw<0x1C, 16>((Pass)more[4], MorePass<4, 0x1C, 16>, "107F430 2 groups");
    TestDraw<0x1C, 16>((Pass)more[5], MorePass<5, 0x1C, 16>, "CE0B60 2 groups");
    TestHistory((Lookup)lookup);
    TestLights((Step)next, (Affects)affects);
    TestFaces(remap);
    TestCrc((Sum)sum);
    printf("PASS %d inputs per replacement\n", trials);
}
