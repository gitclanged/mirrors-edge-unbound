// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// The visibility loop of the game itself (0xCE3A5B to 0xCE43E9) with and without our step, on random levels: the same objects must reach the rest of
// the function in the same order, and the same objects must lose their bit. The rest of the function is cut off right after the box test.
#include "game_image.h"
#include "../src/render/visible.cpp"
#include <vector>
#include <cmath>

static std::vector<int> g_reached; static Bits* g_visible; static std::vector<uint32_t> g_bitsThen;
static void __cdecl Reached(int index) { g_reached.push_back(index); g_bitsThen.push_back(g_visible->Words()[index >> 5]); }
__declspec(naked) static void Body() {                                     // in place of the code from 0xCE3C72 on: note the object, on to the next
    __asm {
        push dword ptr [esp+4Ch]
        call Reached
        add esp, 4
        mov ecx, 0xCE43A6
        jmp ecx
    }
}
__declspec(naked) static void Leave() { __asm { add esp, 180h } __asm { pop edi } __asm { pop esi } __asm { pop ebx } __asm { mov esp, ebp } __asm { pop ebp } __asm { ret } }
__declspec(naked) static void __cdecl Loop(void* renderer) {
    __asm {
        push ebp
        mov ebp, esp
        and esp, 0FFFFFFF0h
        push ebx
        push esi
        push edi
        sub esp, 180h
        mov eax, [ebp+8]
        mov [esp+14h], eax
        mov ecx, 0xCE3A5B
        jmp ecx
    }
}
static void Ours(bool on) {
    game::Jump(0xCE3A93, on ? (void*)FirstObject : (void*)0x403600, 0xE8); game::Jump(0xCE43D3, on ? (void*)NextObject : (void*)0x403600, 0xE8);
}
int main() {
    game::Load(); game::Jump(0xCE3C72, (void*)Body); game::Jump(0xCE43E9, (void*)Leave);
    CHECK(Matches(0xCE3A98, 0x1DA, 0xA1011B51) && Matches(0x103C970, 0x94, 0x52A56A35));
    constexpr int kMost = 4096; constexpr int kApart = 832;                 // a component is about this big
    static char scene[0x1000], renderer[0x200], actor[0x200]; static char* components = (char*)_aligned_malloc(kMost * kApart, 64);
    alignas(16) static Object objects[kMost]; alignas(16) static char views[2][0x790]; alignas(16) static __m128 planes[2][8];
    static uint32_t used[kMost / 32], seen[2][kMost / 32];
    ub::At<void*>(renderer, 0) = scene; ub::At<void*>(renderer, 0x44) = views; ub::At<void*>(scene, 0xE18) = objects;
    Bits& alloc = ub::At<Bits>(scene, 0xE30); memset(components, 0, kMost * kApart);
    static int place[kMost]; for (int i = 0; i < kMost; ++i) place[i] = i;
    for (int i = kMost - 1; i > 0; --i) std::swap(place[i], place[game::Random() % (i + 1)]);
    float odd[] = { NAN, INFINITY, -INFINITY, 0, 1e30f, -1e30f, 1e-42f };
    auto level = [&](int n, bool plain) {
        alloc.count = n; alloc.heap = n > 128 || game::Random() & 1 ? used : nullptr; for (int i = 0; i < (n + 31) / 32; ++i) alloc.Words()[i] = plain ? ~0u : game::Random() | game::Random();
        if (n & 31) alloc.Words()[n / 32] &= (1u << (n & 31)) - 1;
        ub::At<int>(renderer, 0x48) = plain || game::Random() % 8 ? 1 : 2;
        for (auto& f : ub::At<float[3]>(actor, 0xE8)) f = game::Uniform(-500, 500);
        for (int v = 0; v < 2; ++v) {
            char* w = views[v]; ub::At<int>(w, 0x248) = !plain && game::Random() % 8 == 0; ub::At<float>(w, 0x1DC) = plain || game::Random() % 8 ? 1.0f : 0.0f;
            for (int i = 0; i < 3; ++i) ub::At<float>(w, 0x1D0 + 4 * i) = game::Uniform(-1000, 1000);
            ub::At<float>(w, 0x240) = plain ? 1 : game::Uniform(.5f, 1.5f); ub::At<float>(w, 0x244) = plain || game::Random() & 1 ? 0 : game::Uniform(1e6f, 1e8f); ub::At<void*>(w, 0x14) = game::Random() & 1 ? actor : nullptr;
            ub::At<void*>(w, 0x1EC) = planes[v]; int np = ub::At<int>(w, 0x1F0) = plain ? 5 : game::Random() % 9;
            for (int k = 0; k < 8; ++k) {                                   // normals out, like the engine's, all through the eye
                float x = game::Uniform(-1, 1), y = game::Uniform(-1, 1), z = game::Uniform(-1, 1), l = sqrtf(x * x + y * y + z * z) + 1e-9f; if (k >= np) x = y = z = 0;
                float* p = (float*)&planes[v][k / 4 * 4]; int lane = k & 3; float dist = 0; for (int i = 0; i < 3; ++i) { float c = (i == 0 ? x : i == 1 ? y : z) / l; p[4 * i + lane] = c; dist += c * ub::At<float>(w, 0x1D0 + 4 * i); } p[12 + lane] = dist + game::Uniform(0, 50);
            }
            Bits& vis = ub::At<Bits>(w, 0x26C); vis.count = n; vis.heap = n > 128 || game::Random() & 1 ? seen[v] : nullptr; for (int i = 0; i < (n + 31) / 32; ++i) vis.Words()[i] = plain || game::Random() % 4 ? ~0u : game::Random() | game::Random();
        }
        for (int i = 0; i < n; ++i) {
            Object& o = objects[i]; o.component = components + place[i] * kApart; for (auto& c : o.center) c = game::Uniform(-10000, 10000); o.radius = game::Uniform(0, 1500); o.farthest = plain ? (i % 4 ? 1e9f : game::Uniform(1000, 9000)) : game::Uniform(500, 20000);
            ub::At<int>(o.component, 0x1B4) = !plain && game::Random() % 16 == 0; ub::At<uint8_t>(o.component, 0xFC) = game::Random() % 4 ? 0 : 0x20;
            if (!plain && game::Random() % 64 == 0) (&o.center[0])[game::Random() % 3] = odd[game::Random() % 7];
            if (!plain && game::Random() % 64 == 0) (game::Random() & 1 ? o.radius : o.farthest) = odd[game::Random() % 7];
        }
    };
    long all = 0, reached = 0;
    for (int round = 0; round < 60000; ++round) {
        level(round % 50 ? game::Random() % 200 : game::Random() % kMost, false); Bits before[2], after[2][2]; static uint32_t start[2][kMost / 32], end[2][2][kMost / 32]; std::vector<int> order[2]; std::vector<uint32_t> then[2];
        for (int v = 0; v < 2; ++v) { before[v] = ub::At<Bits>(views[v], 0x26C); memcpy(start[v], seen[v], sizeof seen[v]); }
        for (int k = 0; k < 2; ++k) {
            for (int v = 0; v < 2; ++v) { ub::At<Bits>(views[v], 0x26C) = before[v]; memcpy(seen[v], start[v], sizeof seen[v]); }
            g_reached.clear(); g_bitsThen.clear(); g_visible = &ub::At<Bits>(views[0], 0x26C); Ours(k == 1); Loop(renderer); order[k] = g_reached; then[k] = g_bitsThen;
            for (int v = 0; v < 2; ++v) { after[k][v] = ub::At<Bits>(views[v], 0x26C); memcpy(end[k][v], seen[v], sizeof seen[v]); }
        }
        CHECK(order[0] == order[1]); CHECK(then[0] == then[1]); CHECK(!memcmp(end[0], end[1], sizeof end[0]) && !memcmp(after[0], after[1], sizeof after[0]));
        all += alloc.count; reached += (long)order[0].size();
    }
    printf("same: 60000 random levels, %ld objects, %ld reached the rest of the function\n", all, reached);
    // How long: a level of 4000 objects whose components lie anywhere in memory, about as many as this game has.
    level(4000, true); static uint32_t fresh[kMost / 32]; memset(fresh, 0xFF, sizeof fresh); g_reached.reserve(kMost); g_bitsThen.reserve(kMost);
    auto run = [&](bool ours) { memcpy(seen[0], fresh, sizeof fresh); g_reached.clear(); g_bitsThen.clear(); Ours(ours); Loop(renderer); };
    run(false); printf("4000 objects, %zu left\n", g_reached.size());
    game::Compare("visibility loop, 4000 objects", 200, [&] { run(false); }, [&] { run(true); });
    static char flush[8 << 20]; volatile int sink = 0;                       // the rest of a frame pushes the components out of the 1 MB cache
    auto cold = [&](bool ours) { for (size_t i = 0; i < sizeof flush; i += 64) sink += flush[i]; LARGE_INTEGER a, b; QueryPerformanceCounter(&a); run(ours); QueryPerformanceCounter(&b); return (double)(b.QuadPart - a.QuadPart); };
    double t[2] = {}; for (int i = 0; i < 400; ++i) t[i & 1] += cold(i & 1); LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    printf("the same with a cold second-level cache: %.1f -> %.1f us\n", t[0] * 1e6 / f.QuadPart / 200, t[1] * 1e6 / f.QuadPart / 200);
    return 0;
}
