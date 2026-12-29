// The game's program file at its own addresses inside a test, so that its functions run as they are. Nothing of it is started, nothing is stored here.
// The test must be linked below those addresses. test.bat takes the options from a line at the start of the test:
//   // link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "game_file.h"
#include <cstring>

#pragma bss_seg(".game")
static char g_room[0x2100000];                                          // covers 0x401000 to the end of the game's data
#pragma bss_seg()

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

namespace game {
inline LONG WINAPI Crash(EXCEPTION_POINTERS* e) {
    printf("CRASH %08lX at %p, address %p, return to %p\n", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress, (void*)e->ExceptionRecord->ExceptionInformation[1], *(void**)e->ContextRecord->Esp);
    TerminateProcess(GetCurrentProcess(), 3); return 0;
}
// The proxy of the game's memory manager: Malloc, Realloc, Free are the slots 1 to 3.
inline void __fastcall Nothing(void*, void*) {}
inline void* __fastcall Malloc(void*, void*, unsigned n, unsigned) { void* p = n ? _aligned_malloc(n, 16) : nullptr; return p ? memset(p, 0, n) : p; }    // zeroed, so that runs can be compared
inline void* __fastcall Realloc(void* self, void* x, void* p, unsigned n, unsigned a) { if (!p) return Malloc(self, x, n, a); if (!n) { _aligned_free(p); return nullptr; } return _aligned_realloc(p, n, 16); }
inline void __fastcall Free(void*, void*, void* p) { _aligned_free(p); }

inline void Jump(uintptr_t at, const void* to, uint8_t op = 0xE9) { *(uint8_t*)at = op; *(int32_t*)(at + 1) = (int32_t)((uintptr_t)to - at - 5); }
inline void Load(bool reportFirstChance = true) {
    FILE* f = test_files::OpenGame();
    setvbuf(stdout, nullptr, _IONBF, 0); DWORD old;
    CHECK((uintptr_t)g_room < 0x400000 && VirtualProtect(g_room, sizeof g_room, PAGE_EXECUTE_READWRITE, &old));
    if (reportFirstChance) AddVectoredExceptionHandler(1, Crash);          // graphics drivers can raise and handle their own exceptions
    CHECK(f && !fseek(f, 0x1000, SEEK_SET)); fread((void*)0x401000, 1, 0x1F98000 - 0x401000, f); fclose(f);          // file offsets equal addresses up to the end of .data
    static void* slots[4] = { (void*)Nothing, (void*)Malloc, (void*)Realloc, (void*)Free }; static void* manager = slots;
    *(void**)0x2018708 = &manager;
    Jump(0x131110C, (void*)memcpy); Jump(0x1311002, (void*)memset);                                                // two of its imports
}
inline void Call(uintptr_t at, const void* to) { CHECK(*(uint8_t*)at == 0xE8); Jump(at, to, 0xE8); }

inline uint32_t Random() { static uint32_t x = 0x31415926u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
inline float Uniform(float a, float b) { return a + (b - a) * ((Random() >> 8) / 16777216.0f); }
// Median time of one call in nanoseconds, the two versions in turns.
template<class A, class B> void Compare(const char* what, int calls, A before, B after) {
    LARGE_INTEGER f; QueryPerformanceFrequency(&f); double t[2][9];
    for (int i = 0; i < 9; ++i) for (int k = 0; k < 2; ++k) {
        LARGE_INTEGER a, b; QueryPerformanceCounter(&a); for (int j = 0; j < calls; ++j) if (k) after(); else before();
        QueryPerformanceCounter(&b); t[k][i] = (b.QuadPart - a.QuadPart) * 1e9 / f.QuadPart / calls;
    }
    for (auto& r : t) for (int i = 0; i < 9; ++i) for (int j = i + 1; j < 9; ++j) if (r[j] < r[i]) { double x = r[i]; r[i] = r[j]; r[j] = x; }
    printf("%-46s %10.1f -> %10.1f ns\n", what, t[0][4], t[1][4]);
}
} // namespace game
