// Runs the game's own UObject::ProcessInternal and CallFunction next to the versions in src/core/fast_tick.cpp on random functions, objects and byte
// code, and compares every call they make, the script position, the object and the result. Reads the original program file, holds none of it.
// Not part of test.bat because it must be linked below the game's addresses. From this folder, in a 32-bit compiler prompt:
//   cl /std:c++20 /O2 /EHsc script_vm_compare.cpp /link /BASE:0x10000 /FIXED /SECTION:.game,ERW     then     script_vm_compare <MirrorsEdge.exe>
#include "../src/core/fast_tick.cpp"
#include <cstdio>
#include <random>
#include <vector>
namespace ub { void Log(const char*, ...) {} bool CfgBool(const char*, const char*, bool d) { return d; } bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { return true; } void* FindObject(const char*, const char*) { return nullptr; } bool IsA(const void*, const void*) { return false; } ModuleReg::ModuleReg(Module*) {} }
using ub::At; using ub::Global;
static std::vector<uint64_t> trace; static uint8_t* g_code; static void* g_result; static char* g_self; static uint32_t g_sf[16];
static void T(uint64_t v) { trace.push_back(v); }
static void __fastcall Native(void* self, void*, ub::Frame* f, void* res) {     // ops 0..255 all come here; the op is the byte before code
    uint8_t op = f->code[-1];
    T(op); T(f->code - g_code); T((char*)self - g_self); T(res == g_result); T(At<uint32_t>(g_self, 8));
    if (op >= 0x80) f->code += op & 3;                                           // operands
    if (op == 0x30) At<uint32_t>(g_self, 8) ^= 2;                                // a statement that touches the flag
    if (op == 0x31) f->object = f->object == g_self ? g_self + 0x400 : g_self;
    if (op == 0x32) memset(res, 0x5A, res == g_result ? 16 : 64);
    if (op == 0x33 && res == g_result) *(int*)res = 77;
}
static void __fastcall FnNative(void* self, void*, ub::Frame* f, void* res) { T(0xF0); T((char*)self - g_self); T((uintptr_t)f); T((uintptr_t)res); Global<uint32_t>(0x201872C) |= 2; }
static int g_customRet;
static int __fastcall Custom(void* self, void*, void* fn, void* parms, void* stack) { T(0xC0); T((char*)self - g_self); T((uintptr_t)fn); T(stack != 0); return g_customRet; }
static void __fastcall Dtor(void* p, void*, void* v) { T(0xD0); T((uintptr_t)p); T(v == g_result); }
static void* __fastcall SuperOf(void*, void*) { return nullptr; }
static void __cdecl Bad() { printf("cookie failure\n"); ExitProcess(5); }
static LONG WINAPI Crash(EXCEPTION_POINTERS* e) { printf("CRASH %08lX at %p addr %p\n", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress, (void*)e->ExceptionRecord->ExceptionInformation[1]); TerminateProcess(GetCurrentProcess(), 3); return 0; }
#pragma bss_seg(".game")
static char room[0x2100000];
#pragma bss_seg()
int main(int c, char** v) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    DWORD o; printf("room %p\n", room); if ((uintptr_t)room > 0x400000 || !VirtualProtect(room, sizeof room, PAGE_EXECUTE_READWRITE, &o)) return 1;
    SetUnhandledExceptionFilter(Crash);
    FILE* f = c > 1 ? fopen(v[1], "rb") : nullptr; if (!f) { printf("which MirrorsEdge.exe?\n"); return 1; }
    fread((void*)0x401000, 1, 0x1f98000 - 0x401000, (fseek(f, 0x1000, SEEK_SET), f)); fclose(f);   // file offsets equal addresses up to the end of .data
    Global<void*>(0x1a8b84c) = (void*)(void*(__cdecl*)(void*, int, size_t))memset;
    int32_t rel = (int32_t)((uintptr_t)Bad - (0x1310ffd + 5)); Global<uint8_t>(0x1310ffd) = 0xE9; Global<int32_t>(0x1310ffe) = rel;
    for (int i = 0; i < 256; ++i) Global<void*>(0x20504E0 + i * 4) = (void*)Native;
    oProcessInternal = (NativeFn)0x1148D50; oCallFunction = (CallFn)0x114A7E0;
    static char self[0x1000], world[0x1000], wi[0x1000], demo[0x100], fn[0x200], pcls[0x100], prop[2][0x100], result[2][256]; static uintptr_t vt[0x200], fvt[0x100], pvt[0x100];
    static uint8_t code[256]; g_code = code; g_self = self;
    fvt[0x128 / 4] = (uintptr_t)SuperOf; pvt[0x160 / 4] = (uintptr_t)Dtor;
    std::mt19937 r(123); int n[8] = {};
    for (int it = 0; it < 3000000; ++it) {
        int kind = r() % 3; vt[0x40] = kind == 0 ? 0x113F310 : kind == 1 ? 0xEF8DC0 : (uintptr_t)Custom; g_customRet = r() % 3 == 0;
        uint32_t flags = (r() & r()) & (0x20 | 0x2000 | 0x500 | 0x40 | 0x1000000 | 0x200000 | 2); uint32_t name = r() % 3 ? 296 + r() % 72 : r();
        memset(fn, 0, sizeof fn); At<void*>(fn, 0) = fvt; At<int>(fn, 4) = 5; At<uint32_t>(fn, 0x2C) = name; At<uint32_t>(fn, 0x90) = flags; At<void*>(fn, 0xAC) = (void*)FnNative;
        int props = r() % 3; At<uint32_t>(pcls, 0xE4) = 0x8000;
        for (int k = 0; k < 2; ++k) { memset(prop[k], 0, 0x100); At<void*>(prop[k], 0) = pvt; At<void*>(prop[k], 0x34) = pcls; }
        if (props) At<void*>(fn, 0x4C) = prop[0]; if (props == 2) At<void*>(prop[0], 0x40) = prop[1];
        At<uint32_t>(prop[0], 0x4C) = props == 1 ? (r() % 4 ? 0x480 : 0x80) | (r() & 0x400000) : 0x80; At<uint32_t>(prop[1], 0x4C) = 0x480 | (r() & 0x400000);
        for (auto& p : prop) { At<int>(p, 0x44) = 1 + r() % 3; At<int>(p, 0x48) = 1 + r() % 40; }
        memset(self, 0, sizeof self); At<void*>(self, 0) = vt; At<uint32_t>(self, 8) = r() & r(); At<uint32_t>(self, 0xC) = r() & r();  At<uint8_t>(self, 0x3C) = (r() & r()) & 0x40; At<uint8_t>(self, 0x6A) = r() % 4; At<void*>(self, 0x9C) = wi; At<uint8_t>(wi, 0xC9C) = r() % 4 ? 0 : 1 + r() % 3;
        g_sf[8] = r(); g_sf[9] = r(); At<void*>(self, 0x18) = r() % 4 ? g_sf : nullptr;
        Global<void*>(0x1FFBCA4) = world; At<void*>(world, 0x118) = r() % 6 ? nullptr : demo; At<int>(demo, 0x50) = 1;
        int len = r() % 12, at = 0; for (int k = 0; k < len; ++k) { uint8_t op = r() % 5 == 0 ? 0x30 + r() % 4 : r(); if (op == 4) op = 5; code[at++] = op; if (op >= 0x80) at += op & 3; }
        code[at++] = 4; code[at++] = r() % 3 ? 0x33 : 0x0B; code[at++] = r() & 1 ? 0x41 : 0x05; code[at] = 4; code[at + 1] = 4;
        for (auto& x : result) memset(x, 0xAB, 256);
        char s0[0x1000]; memcpy(s0, self, sizeof s0);
        ub::Frame fr[2]; std::vector<uint64_t> t[2]; char end[2][0x20]; uint32_t g[2];
        bool call = r() % 4 == 0; if (call) { At<uint16_t>(fn, 0x94) = r() & 1 ? 7 : 0; if (!At<uint16_t>(fn, 0x94)) At<uint32_t>(fn, 0x90) = 0x400 | (flags & 0x2020); }
        static ub::Frame shared;
        for (int k = 0; k < 2; ++k) {
            memcpy(self, s0, sizeof s0); trace.clear(); shared = { nullptr, fn, self, code, (uint8_t*)demo }; g_result = result[0]; memset(result[0], 0xAB, 256); Global<uint32_t>(0x201872C) = 0xF3;
            if (call) { if (k) HookCallFunction(self, nullptr, &shared, g_result, fn); else { if (At<uint16_t>(fn, 0x94) == 0 && (kind == 1 || g_customRet)) { t[0].clear(); break; } oCallFunction(self, nullptr, &shared, g_result, fn); } }
            else if (k) HookProcessInternal(self, nullptr, &shared, g_result); else oProcessInternal(self, nullptr, &shared, g_result);
            fr[k] = shared; t[k] = trace; memcpy(end[k], self, 0x20); g[k] = Global<uint32_t>(0x201872C); if (k == 0) memcpy(result[1], result[0], 256);
            if (call && t[k].empty()) break;
        }
        if (call && t[0].empty()) { ++n[2]; continue; }
        ++n[call]; if (!call) ++n[t[0].size() > 5 ? 3 : 4];
        if (t[0] != t[1] || memcmp(end[0], end[1], 0x20) || g[0] != g[1] || fr[0].code != fr[1].code || fr[0].object != fr[1].object || memcmp(result[0], result[1], 256)) {
            printf("DIFFERENT at %d: call %d kind %d flags %X name %u trace %zu/%zu\n", it, call, kind, flags, name, t[0].size(), t[1].size()); return 2; }
    }
    printf("same: ProcessInternal %d (ran the body %d, refused %d), CallFunction %d, skipped %d\n", n[0], n[3], n[4], n[1], n[2]);
    return 0;
}
