// The key loop is compared with the game's own machine code, read from the original program file.
#include "../src/core/spare_time.cpp"
#include <cstdio>
#include <cstdlib>
#include "game_file.h"
#include <random>
#include <vector>
#pragma comment(lib, "user32.lib")

int fails; void Check(const char* what, bool ok) { if (!ok) { ++fails; printf("FAIL %s\n", what); } }
static uint8_t g_patch[9], g_expect[9]; static uintptr_t g_patchAt;
namespace ub { bool PatchBytes(uintptr_t at, const void* b, const void* e, size_t n, const char*) { if (n == 9) { g_patchAt = at; memcpy(g_patch, b, 9); memcpy(g_expect, e, 9); } return true; } }

// ---- the key loop
constexpr uintptr_t kFrom = 0x41FBB4, kTo = 0x41FD48;
static SHORT g_down[256]; static int g_calls;
static SHORT __stdcall FakeState(int key) { ++g_calls; return g_down[key & 255]; }
static void* g_getKeyState = (void*)FakeState; static int g_names[10], g_game;
static char g_viewport[0x600], g_client[0x100], g_keyClient[0x10]; static void* g_keyVt[8]; static int g_hash[64]; static int g_map[256][5];
static std::vector<int> g_trace; static std::mt19937 g_side;
static int& State(int key) { return ub::At<int>(g_viewport, 0x7C + key * 4); }
static int __fastcall FakeInputKey(void* self, void*, void* viewport, int ctrl, int name, int number, int event, float amount, int pad) {
    for (int v : { (int)(self == g_keyClient), (int)(viewport == g_viewport), ctrl, name, number, event, (int)amount, pad }) g_trace.push_back(v);
    if (g_side() % 4 == 0) State(g_side() % 256) = g_side() % 2;                     // what the game does with a key can press or release others
    return 1;
}
__declspec(naked) static void __cdecl Run(void* /*code*/, void* /*viewport*/) {
    __asm { push ebp }  __asm { push ebx }  __asm { push esi }  __asm { push edi }  __asm { mov eax, [esp + 20] }  __asm { mov ebx, [esp + 24] }  __asm { sub esp, 40h }  __asm { jmp eax }
}
static uint8_t* Load() {                                             // file offsets equal addresses in this section
    FILE* f = test_files::OpenGame();
    const size_t n = kTo - kFrom; auto* code = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    fseek(f, (long)(kFrom - 0x400000), SEEK_SET); size_t got = fread(code, 1, n, f); fclose(f); if (got != n) return nullptr;
    int moved = 0;
    for (size_t i = 0; i + 4 <= n; ++i) {
        uint32_t v; memcpy(&v, code + i, 4); uint32_t to = 0;
        if (v == 0x1A8BA2C) to = (uint32_t)&g_getKeyState; else if (v == 0x2027FD8) to = (uint32_t)&g_game; else if (v >= 0x1FF9EA0 && v <= 0x1FF9EC4 && v % 4 == 0) to = (uint32_t)&g_names[(v - 0x1FF9EA0) / 4];
        if (to) { memcpy(code + i, &to, 4); ++moved; i += 3; }
    }
    Check("all twelve addresses in the loop found", moved == 12);
    const uint8_t back[] = { 0x83, 0xC4, 0x40, 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 }; memcpy(code + n, back, sizeof back);
    return code;
}
static void Keyboard(std::mt19937& r, bool real) {
    memset(g_viewport, 0, sizeof g_viewport); memset(g_client, 0, sizeof g_client); memset(g_hash, 0xFF, sizeof g_hash);
    ub::At<void*>(g_viewport, 0x54) = g_client; ub::At<void*>(g_viewport, 0x1C) = g_keyClient; ub::At<void*>(g_keyClient, 0) = g_keyVt; g_keyVt[4] = (void*)FakeInputKey;
    ub::At<void*>(g_client, 0x64) = g_map; ub::At<void*>(g_client, 0x98) = !real && r() % 50 == 0 ? nullptr : g_hash; ub::At<int>(g_client, 0x9C) = 64;
    for (int& v : g_names) v = r() % 40;
    g_game = r() % 2; int n = 0; const int held = real ? 0 : r() % 4;
    for (int key = 0; key < 256; ++key) {
        g_down[key] = (SHORT)((r() % 2 ? 0x8000 : 0) | (r() % 2)); State(key) = held == 3 ? r() % 2 : held && r() % 16 == 0;
        if (r() % 256 >= 104) continue;
        int* e = g_map[n]; memset(e, 0xCC, 20); *(uint8_t*)e = (uint8_t)key; e[1] = r() % 40; e[2] = r() % 4 ? 0 : r() % 40; e[3] = g_hash[key & 63]; g_hash[key & 63] = n++;
        if (r() % 8 == 0) { int k = (r() % 5) * 2; e[1] = g_names[k]; e[2] = g_names[k + 1]; }       // the mouse buttons go another way
    }
}
static void Keys() {
    Early(); Check("the patch goes where the test expects it", g_patchAt == 0x41FBC0 && g_patch[0] == 0xE9);
    int32_t rel; memcpy(&rel, g_patch + 1, 4); Check("the jump arrives", 0x41FBC5u + rel == (uintptr_t)HeldKeys);
    if (fails) return;
    uint8_t* stock = Load(); if (!stock) { Check("short game file", false); return; }
    uint8_t* ours = stock + 2048; memcpy(ours, stock, 1024); uint8_t* site = ours + (0x41FBC0 - kFrom);
    Check("expected bytes", !memcmp(site, g_expect, 9)); memcpy(site, g_patch, 9); rel = (int32_t)((uintptr_t)HeldKeys - (uintptr_t)(site + 5)); memcpy(site + 1, &rel, 4);
    g_askKey = (uintptr_t)ours + (0x41FBC9 - kFrom); g_keysDone = (uintptr_t)ours + (kTo - kFrom);
    std::mt19937 r(5); int events = 0, asked[2] = {}, different = 0;
    for (int i = 0; i < 200000; ++i) {
        Keyboard(r, false); const unsigned seed = r(); static char before[sizeof g_viewport], after[sizeof g_viewport]; memcpy(before, g_viewport, sizeof before);
        g_trace.clear(); g_side.seed(seed); g_calls = 0; Run(stock, g_viewport); asked[0] += g_calls; std::vector<int> want = g_trace; memcpy(after, g_viewport, sizeof after);
        memcpy(g_viewport, before, sizeof before); g_trace.clear(); g_side.seed(seed); g_calls = 0; Run(ours, g_viewport); asked[1] += g_calls;
        different += want != g_trace || memcmp(after, g_viewport, sizeof after); events += (int)want.size() / 8;
    }
    Check("same key events and same key states as the game's own loop", different == 0); Check("something happened", events > 100000);
    printf("key loop: 200000 random keyboards, %d different, %d events, questions %d -> %d\n", different, events, asked[0], asked[1]);
    g_getKeyState = (void*)GetKeyState; Keyboard(r, true);                          // nothing pressed, the real Windows call
    double us[2]; for (int k = 0; k < 2; ++k) { double best = 1e9; for (int j = 0; j < 40; ++j) { double t = ub::Now(); for (int i = 0; i < 25; ++i) Run(k ? ours : stock, g_viewport); best = std::min(best, (ub::Now() - t) / 25); } us[k] = best * 1e6; }
    printf("key loop with the real GetKeyState, no key held: %.2f us -> %.2f us\n", us[0], us[1]);
}

int main() {
    // ---- the rate
    for (double fps : { 20., 45., 62., 72., 90., 144., 333., 620., 1500. }) {
        spare::Beat b; int turns = 0; const int n = (int)(fps * 20); double longest = 0, last = 1000;
        for (int i = 1; i <= n; ++i) { double t = 1000 + i / fps; if (b.Due(t, false)) { ++turns; longest = std::max(longest, t - last); last = t; } }
        const double want = std::min(fps, 62.) * 20; if (std::abs(turns - want) > want * .01 + 2) { ++fails; printf("FAIL rate at %.0f: %d turns, not %.0f\n", fps, turns, want); }
        Check("never later than one step and one frame", longest <= ub::kStockDt + 1 / fps + 1e-6);
    }
    { spare::Beat b; Check("first", b.Due(5, false)); Check("too soon", !b.Due(5.001, false)); Check("a new sound at once", b.Due(5.002, true)); Check("then a full step", !b.Due(5.017, false) && b.Due(5.0185, false));
      Check("after a pause once, not many times", b.Due(9, false) && b.Due(9.0001, false) == false && !b.Due(9.01, false)); Check("clock went back", b.Due(1, false)); }

    Keys();
    printf("spare time: %d failures\n", fails); return fails != 0;
}
