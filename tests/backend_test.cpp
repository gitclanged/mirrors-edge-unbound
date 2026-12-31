// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Offline test: a change of Vertical Sync alone resets the device, once per change and at no other time. The tick of the renderer is the game's own.
#include "game_image.h"
static HWND g_focus = (HWND)1;
#define GetFocus() g_focus
#include <d3d9.h>
static HMODULE proxy = (HMODULE)1, dxvk = (HMODULE)2, chosenDll;
static int nativeCalls, privateCalls, importChecks;
static IDirect3D9* WINAPI Native(UINT) { ++nativeCalls; return nullptr; }
static uintptr_t methods[17];
static UINT WINAPI AdapterCount(IDirect3D9*) { return 1; }
static uintptr_t* privateVtable = methods;
static IDirect3D9* WINAPI Private(UINT) { ++privateCalls; return (IDirect3D9*)&privateVtable; }
static FARPROC WINAPI Export(HMODULE m, LPCSTR name) {
    if (strcmp(name, "Direct3DCreate9")) return nullptr;
    return (FARPROC)(m == proxy ? Native : Private);
}
#define LoadLibraryExW(path, file, flags) chosenDll
#define GetModuleHandleW(name) proxy
#define GetProcAddress Export
#include "../src/render/backend.cpp"
#undef GetProcAddress
#undef GetModuleHandleW
#undef LoadLibraryExW
#pragma comment(lib, "user32.lib")
namespace ub {
int missing, native;
void Log(const char* msg, ...) {
    if (strstr(msg, "DXVK did not start")) ++missing;
    if (!strcmp(msg, "renderer: native D3D9")) ++native;
}
bool HookSlot(uintptr_t at, unsigned off, uintptr_t expected, void*, void**, const char*) {
    if (at == (uintptr_t)methods) {
        CHECK(off == 16 * sizeof(void*) && expected == methods[16]);
        return true;
    }
    CHECK(at == 0x1A8BC3C && !off && expected == (uintptr_t)Native);
    ++importChecks;
    return false; // another mod changed this slot, keep the independent reset hook
}
Module rate{};
bool hasRate, antiLagRow;
Module* Registered(const char* name) { return hasRate && !strcmp(name, "Rate") ? &rate : nullptr; }
void (*change)(const char*);
bool RegisterMenuSetting(const char*, const char* key, void (*apply)(const char*)) {
    change = apply;
    CHECK(!strcmp(key, "AntiLag"));
    antiLagRow = true;
    return true;
}
void OnDevice(IDirect3DDevice9*) {}
HMODULE Self() { return nullptr; }
bool HookFn(uintptr_t at, void*, void** original, const char* expect, size_t n, const char*) { CHECK(!memcmp((void*)at, expect, n)); *original = (void*)at; return true; }
}
static char g_rhi[0x40], g_world[0x60], g_level[0x50], g_info[0x200], g_engine[0x460]; static void* g_actors[1] = { g_info }; static int g_resets; static bool g_deaf;
static int& Lost() { return ub::At<int>(g_rhi, 0x28); }
static void __fastcall Update(void* rhi, void*) {                          // in place of 0x18AEF20, which sets the device up again
    CHECK(rhi == g_rhi && Lost()); if (!g_focus) return;
    ++g_resets; Lost() = 0; if (!g_deaf) ub::Shared().vsync = ub::Global<int>(0x1FFA88C) != 0;
}
static int Ticks(int n = 5) { const int was = g_resets; while (n--) RhiTick(g_rhi, nullptr, 0.002f); return g_resets - was; }
static int inputs, disabled;
static void __stdcall Input() { ++inputs; }
static void __stdcall Disable() { ++disabled; }
int main() {
    game::Load(); CHECK(Early() && (uintptr_t)oRhiTick == 0x18B99B0); game::Call(0x18B99B6, (void*)Update);
    CHECK(importChecks == 1 && !oCreate9);
    oCreate9 = Native;
    methods[4] = (uintptr_t)AdapterCount;
    methods[16] = 1;
    chosenDll = proxy;
    CHECK(!Create9(32) && nativeCalls == 1 && !privateCalls && !g_dxvk);
    chosenDll = dxvk;
    CHECK(Create9(32) && privateCalls == 1 && nativeCalls == 1 && g_dxvk);
    g_dxvk = false;
    strcpy_s(g_backend, "native");
    CHECK(!Create9(32) && nativeCalls == 2 && privateCalls == 1);
    CHECK(creation.Previous(&privateVtable) == (CreateDevice_t)1);
    wcscpy_s(g_path, L"build");
    CHECK(!ub::HasVulkanFile());
    CHECK(GetModuleFileNameW(nullptr, g_path, _countof(g_path)) && ub::HasVulkanFile());
    wcscat_s(g_path, L".absent");
    CHECK(!ub::HasVulkanFile());
    strcpy_s(g_backend, "dxvk");
    chosenDll = nullptr;
    CHECK(!Create9(32) && !Create9(32) && nativeCalls == 4 && privateCalls == 1);
    CHECK(ub::missing == 1 && ub::native == 1);                              // three fallbacks and one native start, each finding logged once
    g_antiLagInput = Input;
    Ready(); CHECK(!ub::antiLagRow);
    ub::hasRate = true;
    Ready(); CHECK(!ub::antiLagRow);
    ub::rate.on = true;
    Ready(); CHECK(!ub::antiLagRow);   // older renderer cannot undo a preview
    g_antiLagDisable = Disable;
    Ready(); CHECK(ub::antiLagRow);
    ub::change("1"); ub::BeforeInput();
    ub::change("0"); ub::BeforeInput();
    CHECK(inputs == 1 && disabled == 1);
    ub::change("1"); ub::BeforeInput();
    CHECK(inputs == 2 && disabled == 1);
    int& sync = ub::Global<int>(0x1FFA88C); unsigned& flags = ub::At<unsigned>(g_info, 0x1D0); void*& device = ub::At<void*>(g_rhi, 0x10);
    ub::Global<void*>(0x1FFBCA4) = g_world; ub::Global<void*>(0x1FF8B20) = g_engine; ub::At<void*>(g_world, 0x50) = g_level; ub::At<void*>(g_level, 0x3C) = g_actors; ub::At<int>(g_level, 0x40) = 1;
    flags = 0x200; device = g_rhi;
    CHECK(Ticks() == 0);                                                     // nothing changed
    sync = 1; CHECK(Ticks(1) == 1 && ub::Shared().vsync && Ticks() == 0);           // on, off, on: one each, in the same tick
    sync = 0; CHECK(Ticks(1) == 1 && !ub::Shared().vsync && Ticks() == 0);
    sync = 1; CHECK(Ticks(1) == 1 && Ticks() == 0); sync = 0; sync = 1; CHECK(Ticks() == 0);      // there and back between two ticks
    ub::Shared().vsync = false; sync = 0; CHECK(Ticks() == 0);                      // a change of resolution has brought the value already
    flags = 0x2200; sync = 1; CHECK(Ticks() == 0); flags = 0x200; CHECK(Ticks() == 1);            // a level loads: afterwards
    ub::Global<void*>(0x1FFBCA4) = nullptr; sync = 0; CHECK(Ticks() == 0); ub::Global<void*>(0x1FFBCA4) = g_world; CHECK(Ticks() == 1);
    g_focus = nullptr; sync = 1; CHECK(Ticks() == 0 && !Lost()); g_focus = (HWND)1; CHECK(Ticks() == 1);
    g_focus = nullptr; Lost() = 1; sync = 0; CHECK(Ticks() == 0 && Lost()); g_focus = (HWND)1; CHECK(Ticks() == 1 && !ub::Shared().vsync);     // lost anyway: that reset takes the value
    device = nullptr; sync = 1; CHECK(Ticks() == 0); device = g_rhi; CHECK(Ticks() == 1);
    g_deaf = true; sync = 0; CHECK(Ticks() == 1); g_deaf = false; sync = 1; CHECK(Ticks() == 0); sync = 0; CHECK(Ticks() == 1);         // the reset did not bring it: no endless row of resets
    Lost() = 1; CHECK(Ticks() == 1);                                         // the game's own reset still works
    puts("backend: ok"); return 0;
}
