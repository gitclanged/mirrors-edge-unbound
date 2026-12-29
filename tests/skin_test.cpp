// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// The game's own function for skinning on the processor (0x108EC30), whole, with and without our two parts, on random models and cloth: what it
// copies to the graphics card must be the same to the last bit.
#include "game_image.h"
#include "../src/render/skin.cpp"
#include <vector>
#include <cmath>

static std::vector<char> g_card;                                        // the vertex buffer
static void* __fastcall Lock(void*, void*, void*, unsigned, unsigned size, unsigned) { g_card.assign(size, 0); return g_card.data(); }
static void __fastcall Unlock(void*, void*, void*) {}
__declspec(naked) static void PointsBefore() { __asm { mov ecx, 26h } __asm { push 108ED81h } __asm { ret } }
__declspec(naked) static void ClothBefore() { __asm { mov eax, [ebx+84h] } __asm { push 1090350h } __asm { ret } }
static void Ours(bool points, bool cloth) {
    if (points) game::Jump(0x108ED7C, (void*)PointsHere); else memcpy((void*)0x108ED7C, "\xB9\x26\0\0\0", 5);
    if (cloth) game::Jump(0x109034A, (void*)ClothHere); else memcpy((void*)0x109034A, "\x8B\x83\x84\0\0", 5);
}
struct Model {
    alignas(16) char self[0x100], mesh[0x300], state[0x100], lod[0x100], object[0x6F0]; void* lods[1];
    std::vector<Chunk> chunks; std::vector<uint16_t> bones, index; std::vector<char> data; std::vector<int> map, parents; std::vector<float> places, normals; __m128* matrices;
    int points, extra;
    ~Model() { _aligned_free(matrices); Clear(); }
    void Clear() { for (int a : {0x4C, 0x58}) { _aligned_free(At<void*>(self, a)); memset(self + a, 0, 12); } }
    static uint16_t Half(bool odd) { return odd ? (uint16_t)game::Random() : (uint16_t)((game::Random() & 0x8000) | (12 + game::Random() % 5) << 10 | (game::Random() & 0x3FF)); }
    void Make(int n, bool plain, bool line) {
        memset(self, 0, sizeof self); memset(mesh, 0, sizeof mesh); memset(state, 0, sizeof state); memset(lod, 0, sizeof lod); memset(object, 0, sizeof object);
        using game::Random; using game::Uniform; constexpr int kBones = 24;
        points = n; matrices = (__m128*)_aligned_malloc(kBones * 64, 16);
        for (int b = 0; b < kBones; ++b) for (int r = 0; r < 4; ++r) matrices[b * 4 + r] = _mm_set_ps(r == 3, r == 3 ? Uniform(-900, 900) : Uniform(-1, 1), r == 3 ? Uniform(-900, 900) : Uniform(-1, 1), r == 3 ? Uniform(-900, 900) : Uniform(-1, 1));
        const bool full = !plain && Random() % 3 == 0; const int sets = plain ? 1 : Random() % 5, stride = 0x1C + (full ? 8 : 4) * (plain ? 1 : 3); data.assign((n + 2) * stride + 64, 0);
        bones.resize(64); for (auto& b : bones) b = Random() % kBones;
        for (int at = 0; at < n;) { const int c = plain ? n : 1 + Random() % (n - at); const int rigid = plain ? 0 : Random() % (c + 1); Chunk k{}; k.first = at; k.bones = bones.data() + Random() % 32; k.rigid = rigid; k.soft = c - rigid; k.influences = plain ? 4 : 1 + Random() % 4; chunks.push_back(k); at += c; }
        for (int i = 0; i < n + 2; ++i) {
            char* v = data.data() + i * stride; for (int k = 0; k < 3; ++k) At<float>(v, k * 4) = line ? k ? 0 : Uniform(-90, 90) : Uniform(-90, 90);
            At<uint32_t>(v, 12) = Random(); At<uint32_t>(v, 16) = Random(); for (int k = 0; k < 4; ++k) At<uint8_t>(v, 0x14 + k) = Random() % 32; At<uint32_t>(v, 0x18) = Random();
            for (int k = 0; k < (plain ? 2 : 6); ++k) if (full) At<float>(v, 0x1C + k * 4) = Uniform(-3, 3); else At<uint16_t>(v, 0x1C + k * 2) = Half(!plain && Random() % 32 == 0);
        }
        index.resize(plain ? n * 6 : Random() % 60 * 3); for (auto& i : index) i = (uint16_t)(Random() % n);
        const bool tears = !plain && Random() % 4 == 0; const int split = plain ? n : 1 + Random() % n; extra = tears ? Random() % 20 : 0; const int cloth = split + extra;
        map.resize(split); for (int i = 0; i < split; ++i) map[i] = i; for (int i = split - 1; i > 0; --i) std::swap(map[i], map[Random() % (i + 1)]);
        if (!plain && Random() % 4 == 0) for (auto& m : map) m = Random() % n;               // two cloth points on one point of the model
        parents.resize(cloth); for (int i = 0; i < cloth; ++i) parents[i] = i ? Random() % i : 0;
        places.resize(cloth * 3); normals.resize(cloth * 3); for (int i = 0; i < cloth * 3; ++i) { places[i] = line && i % 3 ? 0 : Uniform(-20, 20); normals[i] = line ? i % 3 ? 0 : (Random() & 1 ? 1.f : -1.f) : Random() % 64 ? Uniform(-1, 1) : 0; }
        const float odd[] = { INFINITY, -INFINITY, 1e30f, -1e30f, 1e-42f, 0, -0.f, 1e-9f }; if (!plain && Random() % 8 == 0) for (int i = 0; i < cloth * 3; ++i) { if (Random() % 16 == 0) places[i] = odd[Random() % 8]; if (Random() % 16 == 0) normals[i] = odd[Random() % 8]; }
        lods[0] = lod; At<void*>(self, 0x24) = mesh; At<void*>(self, 0x34) = object; At<void*>(self, 0x40) = state; At<int>(self, 0x44) = -1;
        At<void*>(object, 0x494) = At<void*>(object, 0x4B4) = this; At<void*>(mesh, 0xC8) = lods; At<void*>(mesh, 0x15C) = map.data(); At<int>(mesh, 0x160) = split; At<int>(mesh, 0x188) = split;
        At<uint8_t>(mesh, 0x1FC) = tears; At<int>(mesh, 0x16C) = tears && Random() & 1; At<int>(mesh, 0x204) = 20; if (At<int>(mesh, 0x16C)) extra = 0;
        At<void*>(state, 4) = matrices; for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) At<float>(state, 0x20 + r * 16 + c * 4) = c == 3 ? r == 3 : line ? r == c : r == 3 ? Uniform(-900, 900) : Uniform(-1, 1);
        At<void*>(state, 0x60) = places.data(); At<int>(state, 0x64) = extra || !tears ? cloth : split; At<void*>(state, 0x6C) = normals.data(); At<float>(state, 0x78) = plain || Random() % 3 == 0 ? 1.f : Uniform(-.1f, 1); At<int>(state, 0x88) = split + extra; At<void*>(state, 0x8C) = parents.data();
        At<void*>(lod, 0xC) = chunks.data(); At<int>(lod, 0x10) = (int)chunks.size(); At<void*>(lod, 0x4C) = index.data(); At<int>(lod, 0x50) = (int)index.size(); At<int>(lod, 0x84) = n; At<int>(lod, 0xA4) = full; At<int>(lod, 0xAC) = sets; At<void*>(lod, 0xB4) = data.data(); At<int>(lod, 0xB8) = stride;
    }
    void Run() { ((void(__fastcall*)(void*, void*, int, int, int, int))0x108EC30)(self, nullptr, 0, 1, 0, 1); }
};
int main() {
    game::Load(); static void* slots[0x40]; slots[0x38 / 4] = (void*)Lock; slots[0x3C / 4] = (void*)Unlock; static void* device = slots; *(void**)0x1FF8AF0 = &device;
    for (uintptr_t start : {0x1A5DA50, 0x1A5DA90, 0x1A5DAC0, 0x1A5DB00}) ((void(*)())start)();                                // the game's own constants for packed directions
    CHECK(Early()); g_points0 = (void*)PointsBefore; g_cloth0 = (void*)ClothBefore;
    for (int h = 0; h < 65536; ++h) { float want = ((float(__fastcall*)(const uint16_t*))0x4B6DE0)((const uint16_t*)&h); int got = _mm_cvtsi128_si32(Halves(_mm_cvtsi32_si128(h))); CHECK(!memcmp(&want, &got, 4)); }
    printf("same: all 65536 half floats\n");
    long points = 0; int negative = 0;
    for (int round = 0; round < 60000; ++round) {
        Model m; m.Make(1 + game::Random() % 70, false, round % 4 == 0); std::vector<char> card[3];
        for (int k = 0; k < 3; ++k) { m.Clear(); Ours(k >= 1, k == 2); m.Run(); card[k] = g_card; }
        CHECK(card[0].size() >= size_t(m.points * kOut)); points += m.points;
        if (card[0] != card[1]) for (size_t i = 0; i < card[0].size(); ++i) if (card[0][i] != card[1][i]) { printf("round %d: points differ at %zu+%zu\n", round, i / kOut, i % kOut); return 1; }
        if (card[1] != card[2]) for (size_t i = 0; i < card[1].size(); ++i) if (card[1][i] != card[2][i]) { printf("round %d: cloth differs at %zu+%zu of %d points: %02X %02X\n", round, i / kOut, i % kOut, m.points, (uint8_t)card[1][i], (uint8_t)card[2][i]); return 1; }
        for (int i = 0; i < m.points; ++i) negative += At<uint8_t>(card[2].data() + i * kOut, 0x13) == 0;
    }
    printf("same: 60000 random models, %ld points, %d of them mirrored through rounding\n", points, negative);
    CHECK(g_meshes.n == 120000 && g_cloth.n > 0);
    Model m; m.Make(1000, true, false); double best[2] = { 1, 1 }, own = 0;            // the machine is in use: the best of many, in turns
    for (int i = 0; i < 4000; ++i) {
        const int k = i & 1; Ours(k, k); const unsigned before = g_time.n; const double t = ub::Now(); m.Run(); const double d = ub::Now() - t; if (d < best[k]) { best[k] = d; if (k) own = (g_time.n - before) * 0.1; }
    }
    printf("cloth of 1000 points and 2000 triangles, whole function, best of 2000: %.1f -> %.1f us, of which our two parts %.1f\n", best[0] * 1e6, best[1] * 1e6, own);
    return 0;
}
