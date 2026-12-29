// Isolated x86 comparisons against the backup binary. No engine startup.
#include "../src/core/less_work.cpp"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include "game_file.h"
#include <cstring>
#include <float.h>

namespace {
using namespace less_work;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d %s\n", __LINE__, #x); exit(1); } } while (0)

unsigned Random() {
    static unsigned x = 0xD3351237;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}
float Value() { return int(Random()) * (1.f / (1 << 26)); }
float Odd() {
    static constexpr unsigned bits[] = {
        0, 0x80000000, 1, 0x80000001, 0x007FFFFF, 0x00800000, 0x3F800000, 0xBF800000,
        0x7F7FFFFF, 0xFF7FFFFF, 0x7F800000, 0xFF800000, 0x7FC00001, 0xFFC12345, 0x7F800001, 0xFF888888
    };
    return std::bit_cast<float>(bits[Random() % _countof(bits)]);
}

// The supported executable has identical .text RVAs and file offsets.
struct Routines {
    FILE* f;
    uint8_t* base;
    unsigned end = 0;
    Routines() {
        f = test_files::OpenGame();
        base = (uint8_t*)VirtualAlloc(nullptr, 32768, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        CHECK(f && base);
    }
    uint8_t* Read(unsigned addr, unsigned size, unsigned hash) {
        auto* p = base + end;
        end += (size + 31u) & ~15u;
        CHECK(end <= 32768 && !fseek(f, addr - 0x400000, SEEK_SET));
        CHECK(fread(p, 1, size, f) == size);
        CHECK(Match(uintptr_t(p), size, hash));
        return p;
    }
    void Seal() {
        DWORD old;
        CHECK(VirtualProtect(base, 32768, PAGE_EXECUTE_READ, &old));
        CHECK(FlushInstructionCache(GetCurrentProcess(), base, end));
        fclose(f);
    }
    ~Routines() { VirtualFree(base, 0, MEM_RELEASE); }
};

void Address(uint8_t* p, const void* target) { memcpy(p, &target, 4); }
void Branch(uint8_t* p, const void* target, bool jump = false) {
    CHECK(jump || *p == 0xE8);
    *p = jump ? 0xE9 : 0xE8;
    uintptr_t offset = uintptr_t(target) - uintptr_t(p + 5);
    memcpy(p + 1, &offset, 4);
}

volatile unsigned sink;
template<typename F, typename Loop>
void Time(const char* label, int calls, F stock, F fast, Loop loop) {
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    auto run = [&](F fn) {
        LARGE_INTEGER a, b;
        QueryPerformanceCounter(&a);
        sink = loop(fn);
        QueryPerformanceCounter(&b);
        return (b.QuadPart - a.QuadPart) * 1e9 / double(freq.QuadPart) / calls;
    };
    double old[7], now[7];
    for (int i = 0; i < 7; ++i) {
        if (i & 1) { old[i] = run(stock); now[i] = run(fast); }
        else { now[i] = run(fast); old[i] = run(stock); }
    }
    std::sort(old, old+7);
    std::sort(now, now+7);
    printf("%-34s %8.3f -> %8.3f ns\n", label, old[3], now[3]);
}
constexpr int loops = 1 << 17;
float one = 1, minusOne = -1, tiny = .00001f;
void* world;
float __fastcall Clock(void*, void*) { return 1.f; }
using LightFn = void(__fastcall*)(void*, void*, float, float);

LightFn Lighting(Routines& code, bool patched) {
    auto* p = code.Read(0xFF29D0, 0x13A, 0x00DA9B50);
    Address(p+0xE, &world);
    Branch(p+0x1F, (void*)Clock);
    Address(p+0x2E, &tiny);
    Address(p+0x3C, &tiny);
    Address(p+0x61, &one);
    if (patched) {
        Branch(p+0x9C, (void*)BlendSite, true);
        blendDone = uintptr_t(p+0x12E);
    } else {
        auto* mul = code.Read(0xFF1630, 0x267, 0xCD1D8BED);
        auto* add = code.Read(0xFF18A0, 0x27D, 0x2580CC02);
        for (int off : {0x9C, 0xB6, 0xF5, 0x10F}) Branch(p+off, mul);
        for (int off : {0xC7, 0x11D}) Branch(p+off, add);
    }
    return (LightFn)p;
}
void TestLighting(LightFn stock, LightFn fast) {
    float a[184]{}, b[184];
    for (int i = 0; i < loops; ++i) {
        for (float& x : a) x = (i & 1) ? Value() : Odd();
        a[0x34/4] = (i & 2) ? 1.f : .9f;
        float dt = (i & 4) ? Value() : 1.f / (1 + (Random() % 4096));
        memcpy(b, a, sizeof a);
        stock(a, nullptr, dt, .25f);
        fast(b, nullptr, dt, .25f);
        if (memcmp(a, b, sizeof a)) {
            for (int j = 0; j < 184; ++j) if (memcmp(&a[j], &b[j], 4))
                printf("blend at %d, lane %d, %08X vs %08X\n", i, j, std::bit_cast<unsigned>(a[j]), std::bit_cast<unsigned>(b[j]));
            CHECK(false);
        }
    }
    for (float& x : a) x = Value();
    a[0x34/4] = 1;
    Time("SH blend (both arrays)", loops, stock, fast, [&](LightFn fn) {
        for (int i = 0; i < loops; ++i) fn(a, nullptr, .002f, .25f);
        return std::bit_cast<unsigned>(a[20]);
    });
}

using MergeFn = decltype(&Merge);
void TestMerge(MergeFn stock) {
    Box boxes[128]{};
    for (int i = 0; i < (1<<20); ++i) {
        Box a, b;
        for (Box* box : {&a, &b}) {
            for (float& x : box->hi) x = (i & 1) ? Odd() : Value();
            for (float& x : box->lo) x = (i & 1) ? Odd() : Value();
            box->valid = (Random() & 3) ? uint8_t(Random()) : 0;
            for (auto& c : box->padding) c = uint8_t(Random());
        }
        Box other = a;
        CHECK(stock(&a, nullptr, &b) == &a && Merge(&other, nullptr, &b) == &other);
        CHECK(!memcmp(&a, &other, sizeof a));
    }
    for (auto& box : boxes) {
        box.valid = 1;
        for (auto& x : box.lo) x = -fabsf(Value());
        for (auto& x : box.hi) x = fabsf(Value());
    }
    Time("particle box union", loops, stock, Merge, [&](MergeFn fn) {
        Box a{};
        for (int i = 0; i < loops; ++i) {
            if (!(i & 7)) a.valid = 0;
            fn(&a, nullptr, &boxes[i & 127]);
        }
        return std::bit_cast<unsigned>(a.hi[1]);
    });
}

using RegisterCall = decltype(&Register);
void __fastcall StockRegister(void* t, void* d, void* s, void* e) { registerEmitter(t, d, s, e); }

void TestRegistration() {
    struct Render { unsigned pad[2]; void* array[1]; int count, capacity; };
    Render a{}, b{};
    void* data[129]{}, *other[129]{};
    a.array[0] = data; b.array[0] = other;
    a.capacity = b.capacity = 129; // never invoke the allocator in the isolated code
    unsigned char t[112]{}, u[112]{}, items[128][16]{};
    At<void*>(t, 0x6C) = &a;
    At<void*>(u, 0x6C) = &b;
    for (int i = 0; i < loops; ++i) {
        if (!(i % 97)) a.count = b.count = 0;
        if (a.count > 0 && !(Random() & 3)) {
            int j = Random() % a.count;
            data[j] = data[--a.count];
            other[j] = other[--b.count];
        }
        void* emitter = items[Random() & 127];
        StockRegister(t, nullptr, nullptr, emitter);
        Register(u, nullptr, nullptr, emitter);
        CHECK(a.count == b.count && !memcmp(data, other, sizeof data));
    }
    for (int i = 0; i < 128; ++i) data[i] = items[i];
    for (int n : {4, 64, 128}) {
        a.count = n;
        char name[60];
        sprintf_s(name, "emitter registration (%d)", n);
        Time(name, loops, StockRegister, Register, [&](RegisterCall fn) {
            for (int i = 0; i < loops; ++i) fn(t, nullptr, nullptr, items[i & (n-1)]);
            return unsigned(a.count);
        });
    }
    CHECK(counts.present && counts.registrations > counts.present);
}

using FindFn = decltype(&FindFunction);
FindFn OriginalFind(Routines& code) {
    auto* lookup = code.Read(0x80F720, 0x6D, 0xB9DDA140);
    auto* fn = code.Read(0x1109010, 0xB4, 0x556C3C07);
    Branch(fn+0x3A, lookup);
    Branch(fn+0x86, lookup);
    return (FindFn)fn;
}
void TestLookup(FindFn stock) {
    unsigned char self[64]{}, frame[40]{}, nodes[9][256]{}, functions[64][192]{};
    int heads[9][8];
    Entry entries[9][16];
    for (int j = 0; j < 9; ++j) {
        auto* node = nodes[j];
        if (j != 2 && j != 8) At<void*>(node, 0x3C) = nodes[j+1];
        At<Entry*>(node, 0xA8) = entries[j];
        At<int*>(node, 0xDC) = heads[j];
        At<int>(node, 0xE0) = 8;
        for (int& head : heads[j]) head = -1;
        for (int i = 0; i < 16; ++i) {
            unsigned key = Random() & 31, number = Random() & 3;
            int& h = heads[j][key & 7];
            entries[j][i] = {key, number, functions[Random() & 63], h, int(key & 7)};
            h = i;
        }
    }
    for (int i = 0; i < (1<<20); ++i) {
        At<void*>(self, 0x18) = (i & 4) ? frame : nullptr;
        At<void*>(frame, 0x1C) = (i & 8) ? nodes[0] : nullptr;
        At<void*>(self, 0x34) = (i % 37) ? nodes[3] : nullptr;
        int j = Random() % 9;
        At<int*>(nodes[j], 0xDC) = (Random() & 7) ? heads[j] : nullptr;
        Entry& e = entries[j][Random() % 16];
        e.function = (Random() & 3) ? functions[Random() & 63] : nullptr;
        unsigned name = Random() & 31, number = Random() & 3;
        int global = (i & 1) ? 0 : -3;
        CHECK(stock(self, nullptr, name, number, global) == FindFunction(self, nullptr, name, number, global));
    }
    // Two equal keys in a chain. A null first value goes to the parent.
    At<void*>(self, 0x18) = frame;
    At<void*>(frame, 0x1C) = nodes[0];
    At<void*>(self, 0x34) = nodes[3];
    for (int j = 0; j < 9; ++j) {
        At<int*>(nodes[j], 0xDC) = heads[j];
        heads[j][0] = -1;
    }
    entries[0][0] = {64, 9, nullptr, 1, 0};
    entries[0][1] = {64, 9, functions[1], -1, 0};
    heads[0][0] = 0;
    heads[8][0] = 0;
    entries[8][0] = {64, 9, functions[2], -1, 0};
    auto check = [&](void* expected) {
        CHECK(FindFunction(self, nullptr, 64, 9, 0) == expected);
        CHECK(stock(self, nullptr, 64, 9, 0) == expected);
    };
    check(functions[2]);
    entries[0][0].function = functions[3]; check(functions[3]);
    At<unsigned>(functions[3], 0xAC) = 0x1234; check(functions[3]);
    heads[0][0] = -1; heads[8][0] = -1; check(nullptr);
    heads[8][0] = 0; entries[8][0].function = functions[4]; check(functions[4]);
    At<void*>(self, 0x18) = nullptr;
    for (int which : {3, 8, -1}) {
        heads[3][0] = which == 3 ? 0 : -1;
        entries[3][0] = entries[8][0];
        heads[8][0] = which == 8 ? 0 : -1;
        Time(which == 3 ? "function (first)" : which == 8 ? "function (sixth)" : "function (miss)", loops,
             stock, FindFunction, [&](FindFn fn) {
            unsigned sum = 0;
            for (int i = 0; i < loops; ++i) sum += uintptr_t(fn(self, nullptr, 64, 9, 0));
            return sum;
        });
    }
    CHECK(counts.lookups > counts.missing && counts.missing);
}

struct Scene {
    unsigned char actor[384];
    void* list[8];
    unsigned char components[8][96];
    unsigned events, matrix;
};
static Scene scene;
static uintptr_t actorVt[104], normal[80], special[80];
static float trig[16384], negZero = -0.f;
static unsigned char dummyWorld[80];
void Record(unsigned kind, void* c, const float* m = nullptr) {
    scene.events = (scene.events * 37u + kind) ^ uintptr_t(c);
    if (m) for (int i = 0; i < 16; ++i)
        scene.matrix = scene.matrix * 16777619u ^ std::bit_cast<unsigned>(m[i]);
}
void __fastcall Attach(void* c, void*, void*, void*, float* m) { Record(1, c, m); At<unsigned>(c, 0x50) = 1; }
void __fastcall Detach(void* c, void*, int) { Record(2, c); }
void __fastcall Transform(void* c, void*, float* m) { Record(3, c, m); }
void __fastcall Moved(void* c, void*) { Record(4, c); }
void __fastcall Change(void* c, void*) {
    Record(5, c);
    At<float>(scene.actor, 0xE8) += 1; // the next component must still get the earlier matrix
    At<unsigned>(scene.components[7], 0x50) |= 8;
}
void* __fastcall Override(void* actor, void*, float* m) {
    Record(6, actor);
    return ((decltype(&Override))localToWorld)(actor, nullptr, m);
}
void ActorCode(Routines& code) {
    world = dummyWorld;
    for (float& x : trig) x = Value();
    auto* matrix = code.Read(0xB5F1F0, 0x38A, 0xBB1E1368);
    localToWorld = uintptr_t(matrix);
    for (int off : {0x31,0x48,0xC5,0x104,0x113,0x125}) Address(matrix+off+5, trig);
    for (int off : {0x1C4,0x212}) Address(matrix+off+4, &negZero);
    Address(matrix+0x379, &one);
    emptyUpdate = uintptr_t(code.Read(0x471990, 1, 0x460B3072));
    auto* p = code.Read(0xC182B0, 0x14D, 0xC272F50D);
    Address(p+0x34, &world);
    Address(p+0xB4, &world);
    for (int off : {0x65,0xC6,0xF0}) Branch(p+off, (void*)Attach);
    Branch(p+0x82, (void*)Transform);
    update = (UpdateFn)p;
    normal[0x118/4] = uintptr_t(Transform);
    normal[0x120/4] = uintptr_t(Moved);
    normal[0x124/4] = uintptr_t(Detach);
    normal[0x130/4] = emptyUpdate;
    memcpy(special, normal, sizeof normal);
    special[0x130/4] = uintptr_t(Change);
}
void TestActors() {
    unsigned char* a = scene.actor;
    At<void*>(a, 0) = actorVt;
    At<void*>(a, 0x48) = scene.list;
    for (int i = 0; i < loops; ++i) {
        actorVt[0x190/4] = (i & 32) ? localToWorld : uintptr_t(Override);
        At<int>(a, 0x4C) = int(Random() % 10) - 1;
        At<void*>(a, 0x170) = (i & 4) ? scene.components[0] : nullptr;
        for (int j = 0; j < 8; ++j) {
            auto* c = scene.components[j];
            scene.list[j] = (Random() & 7) ? c : nullptr;
            At<void*>(c, 0) = (Random() & 3) ? normal : special;
            At<unsigned>(c, 0x50) = (i & 8) ? Random() : 1;
        }
        At<float>(a, 0xE8) = Value();
        At<float>(a, 0x154) = Value();
        At<int>(a, 0xFC) = Random();
        int collision = i & 1;
        Scene start = scene;
        unsigned clean = counts.clean;
        int result = update(a, nullptr, collision);
        Scene expected = scene;
        scene = start;
        int now = Components(a, nullptr, collision);
        CHECK(!memcmp(&expected, &scene, sizeof scene));
        if (clean != counts.clean) CHECK(now == result);
    }
    CHECK(counts.clean && counts.clean < counts.actors);
    printf("actors: %u clean of %u matched\n", counts.clean, counts.actors);
    actorVt[0x190/4] = localToWorld;
    At<int>(a, 0x4C) = 4;
    for (int i = 0; i < 4; ++i) {
        scene.list[i] = scene.components[i];
        At<void*>(scene.list[i], 0) = normal;
        At<unsigned>(scene.list[i], 0x50) = 1;
    }
    for (int mode : {0,1}) {
        At<void*>(scene.list[3], 0) = mode ? special : normal;
        Time(mode ? "actor (last callback real)" : "actor (4 clean components)", loops, update, Components, [&](UpdateFn fn) {
            unsigned n = 0;
            for (int i = 0; i < loops; ++i) n += fn(a, nullptr, 0);
            return n;
        });
    }
}

using BoundsFn = float*(__fastcall*)(float*, void*, float*, float*);
BoundsFn Bounds(Routines& code, bool patched) {
    auto* p = code.Read(0xB674F0, 0x3F5, 0xBB73EB98);
    Address(p+0x98, &minusOne);
    Address(p+0xF3, &one);
    Address(p+0x133, &minusOne);
    if (patched) {
        // Same relocated prefix as the trampoline for the interior HookFn.
        auto* trampoline = p+0x3F5;
        memcpy(trampoline, p+0x102, 6);
        Branch(trampoline+6, p+0x108, true);
        originalCorners = trampoline;
        radius = uintptr_t(p+0x322);
        Branch(p+0x102, (void*)CornerSite, true);
    }
    return (BoundsFn)p;
}

void TestBounds(BoundsFn stock, BoundsFn fast) {
    constexpr int trials = 1 << 22;
    unsigned saved = _mm_getcsr();
    unsigned control;
    _controlfp_s(&control, 0, 0);
    unsigned oldPc = control & _MCW_PC;
    float src[8]{}, m[16]{}, a[8]{}, b[8]{};
    for (int i = 0; i < trials; ++i) {
        if (!(i % (trials/4))) {
            _mm_setcsr(saved | ((i & (trials/4)) ? 0x8040 : 0));
            _controlfp_s(&control, (i & (trials/2)) ? _PC_24 : _PC_53, _MCW_PC);
        }
        for (auto& v : src) v = Value();
        for (auto& v : m) v = Value();
        switch (i & 15) {
        case 0: for (auto& v : src) v = Odd(); break;
        case 1: for (auto& v : m) v = Odd(); break;
        case 2:
            for (auto& v : src) v = std::bit_cast<float>(Random());
            for (auto& v : m) v = std::bit_cast<float>(Random());
            break;
        case 3: memset(m, 0, sizeof m); m[0] = m[5] = m[10] = m[15] = 1; break;
        case 4: memset(m, 0, sizeof m); break;
        case 5: src[3] = -0.f; src[4] = Odd(); break;
        case 6: src[3] = FLT_MIN; src[4] = FLT_MIN; src[5] = FLT_MIN; break;
        case 7: m[12 + Random()%3] = Odd(); break;
        case 8: m[1] = -1.e20f; m[4] = 1.e20f; m[8] = -1.e-30f; break;
        case 9: for (int j = 3; j < 6; ++j) src[j] = -fabsf(src[j]); break;
        case 10: m[0] = src[3] = FLT_MAX; break;
        }
        bool alias = (i & 63) == 11;
        memcpy(a, src, sizeof a); memcpy(b, src, sizeof b);
        CHECK(stock(alias ? a : src, nullptr, a, m) == a);
        auto* returned = fast(alias ? b : src, nullptr, b, m);
        if (returned != b) printf("box %d wanted %p returned %p fast %u of %u\n", i, b, returned, counts.corners, counts.bounds);
        CHECK(returned == b);
        if (memcmp(a, b, sizeof a)) {
            for (int j = 0; j < 8; ++j) if (memcmp(a+j,b+j,4))
                printf("box %d value %d, %08X vs %08X\n", i, j, std::bit_cast<unsigned>(a[j]), std::bit_cast<unsigned>(b[j]));
            CHECK(false);
        }
    }
    _mm_setcsr(saved);
    _controlfp_s(&control, oldPc, _MCW_PC);
    CHECK(counts.bounds == trials && counts.corners > trials/2 && counts.corners < trials);
    printf("bounds: %u exact of %d (%u fast), including aliases\n", counts.bounds, trials, counts.corners);
    Time("bounds transform", loops, stock, fast, [&](BoundsFn fn) {
        float out[7];
        for (int i = 0; i < loops; ++i) fn(src, nullptr, out, m);
        return std::bit_cast<unsigned>(out[6]);
    });
}
} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    Routines code;
    auto oldLights = Lighting(code, false), lights = Lighting(code, true);
    auto* add = code.Read(0xFC2060, 0x89, 0x390942BF);
    auto* reg = code.Read(0xFC2240, 0x94, 0x8DB90A2A);
    Branch(reg+0x7C, add);
    static unsigned cookie;
    Address(reg+0x11, &cookie);
    registerEmitter = (RegisterFn)reg;
    code.Read(0x1CBF0F0, 4, 0x1FE3B8AC); // mesh vtable +28, not a code prologue
    code.Read(0x10AE827, 0x11, 0x830894C7);
    code.Read(0x10949F0, 0x38F, 0x3B125CE9);
    code.Read(0x1096B30, 0x1E1, 0x5C248C01);
    code.Read(0x10AE8C9, 0x80, 0x56BC274D);
    code.Read(0x10AE610, 0x1DD, 0x6A1BC47D);
    code.Read(0x10AE380, 0x1D2, 0xBC9218AA);
    code.Read(0xD5CF20, 0x18, 0xD50D86D3);
    auto merge = (MergeFn)code.Read(0x7DCB10, 0xBB, 0x05EFBB1E);
    auto find = OriginalFind(code);
    ActorCode(code);
    auto oldBounds = Bounds(code, false), bounds = Bounds(code, true);
    code.Seal();
    TestLighting(oldLights, lights);
    TestRegistration();
    TestMerge(merge);
    TestLookup(find);
    TestActors();
    TestBounds(oldBounds, bounds);
    puts("LessGameWork passed");
}
