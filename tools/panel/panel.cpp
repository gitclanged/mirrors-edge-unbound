// Development only: our detailed frame counter by itself, for comparison videos with the original game or with other mods. It patches no game code. It draws on the
// finished picture and reads the level's clock. build.bat makes panel.dll. Settings come from the environment: UNBOUND_Overlay_Title and so on.
#include "../../src/ui/counter.cpp"
#include "../../src/render/present.cpp"
#include <cstdarg>

namespace ub {
SharedState g_shared{};
void Log(const char* fmt, ...) {
    char line[512];
    va_list args; va_start(args, fmt); vsnprintf(line, sizeof line, fmt, args); va_end(args);
    OutputDebugStringA(line);
}
double Now() { static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f); LARGE_INTEGER t; QueryPerformanceCounter(&t); return (double)t.QuadPart / f.QuadPart; }
void CfgStr(const char* section, const char* key, const char* def, char* out, size_t cap) {
    char name[96]; snprintf(name, sizeof name, "UNBOUND_%s_%s", section, key); const DWORD n = GetEnvironmentVariableA(name, out, (DWORD)cap); if (!n || n >= cap) strcpy_s(out, cap, def);
}
bool CfgBool(const char* section, const char* key, bool def) { char v[16]; CfgStr(section, key, def ? "1" : "0", v, sizeof v); return *v != '0'; }
bool HookSlot(uintptr_t vtable, unsigned off, uintptr_t expect, void* detour, void** original, const char*) {
    auto slot = (uintptr_t*)(vtable + off); DWORD o; if ((expect && *slot != expect) || !VirtualProtect(slot, 4, PAGE_READWRITE, &o)) return false;
    *original = (void*)*slot; *slot = (uintptr_t)detour; VirtualProtect(slot, 4, o, &o); return true;
}
bool RegisterMenuSetting(const char*, const char*, void (*)(const char*)) { return true; }
ModuleReg::ModuleReg(Module*) {}
void* Want(const char*) { return nullptr; }
}

namespace {
// The same clock CountTick reads, but from the render thread, where the level can go away at any time: ask Windows to read it, that cannot crash.
float LevelTime() {
    uintptr_t p = 0x1FFBCA4; float t = 0; for (unsigned off : { 0u, 0x50u, 0x3Cu, 0u }) { SIZE_T n; if (!ReadProcessMemory(GetCurrentProcess(), (void*)(p + off), &p, 4, &n) || !p) return 0; }
    SIZE_T n; return ReadProcessMemory(GetCurrentProcess(), (void*)(p + 0xC34), &t, 4, &n) ? t : 0;
}
// The level's clock moves with every step of the game and never in between, also when another mod shows more pictures than steps.
void CountOnPresent(IDirect3DDevice9*, bool after) {
    static float last; if (after) return;
    const float t = g_clock(); if (t != last) g_steps += 1;
    last = t; g_game.store(t, std::memory_order_relaxed);
}

using Create9_t = IDirect3D9*(WINAPI*)(UINT); Create9_t oCreate9;
using CreateDevice_t = HRESULT(WINAPI*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**); CreateDevice_t oCreateDevice;
HRESULT WINAPI CreateDevice(IDirect3D9* d3d, UINT a, D3DDEVTYPE t, HWND w, DWORD f, D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
    const HRESULT hr = oCreateDevice(d3d, a, t, w, f, pp, out); if (SUCCEEDED(hr) && out && *out) ub::OnDevice(*out); return hr;
}
IDirect3D9* WINAPI Create9(UINT sdk) {
    static const bool ready = (Ready(), true);
    IDirect3D9* d = oCreate9(sdk); if (d && !oCreateDevice) ub::HookSlot(*(uintptr_t*)d, 16 * 4, 0, (void*)CreateDevice, (void**)&oCreateDevice, ""); return d;
}
bool HookGame(char* b = (char*)GetModuleHandleA(nullptr)) {
    auto nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    DWORD impRva = nt->OptionalHeader.DataDirectory[1].VirtualAddress, size = nt->OptionalHeader.SizeOfImage;
    if (!impRva) return false;
    HMODULE d3d = GetModuleHandleA("d3d9.dll");
    uintptr_t resolved = d3d ? (uintptr_t)GetProcAddress(d3d, "Direct3DCreate9") : 0;
    for (auto d = (IMAGE_IMPORT_DESCRIPTOR*)(b + impRva); d->Name; ++d) {
        if (_stricmp(b + d->Name, "d3d9.dll")) continue;
        auto n = (IMAGE_THUNK_DATA*)(b + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        auto f = (IMAGE_THUNK_DATA*)(b + d->FirstThunk);
        for (; n->u1.AddressOfData; ++n, ++f) {
            bool hit = d->OriginalFirstThunk
                ? (!IMAGE_SNAP_BY_ORDINAL(n->u1.Ordinal) && !strcmp(((IMAGE_IMPORT_BY_NAME*)(b + n->u1.AddressOfData))->Name, "Direct3DCreate9"))
                : ((resolved && f->u1.Function == resolved) ||
                   (!IMAGE_SNAP_BY_ORDINAL(n->u1.Ordinal) && n->u1.AddressOfData < size &&
                    !strcmp(((IMAGE_IMPORT_BY_NAME*)(b + n->u1.AddressOfData))->Name, "Direct3DCreate9")));
            if (hit) return ub::HookSlot((uintptr_t)&f->u1.Function, 0, 0, (void*)Create9, (void**)&oCreate9, "");
        }
    }
    return false;
}
}
BOOL APIENTRY DllMain(HMODULE m, DWORD why, LPVOID) {
    if (why != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(m); g_clock = LevelTime; Early();
    if (ub::WantsCounter() || *g_recordPath) ub::Shared().onPresent = CountOnPresent;
    return HookGame();
}
