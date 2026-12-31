// Simulate no adapters, a lost monitor or a refused move. No window or D3D runtime.
// link: user32.lib
#include "../src/core/core.h"
#include <d3d9.h>
#include <cstdio>
#include <cstring>
static bool monitorFound, moved;
static int styles, moves, refuseStyle;
static LONG currentStyle = 123, currentExtended;
static LONG SetStyle(int which, LONG value) {
    ++styles;
    if (which == refuseStyle) { SetLastError(ERROR_ACCESS_DENIED); return 0; }
    LONG& current = which == GWL_STYLE ? currentStyle : currentExtended;
    LONG before = current;
    current = value;
    return before;
}
static DWORD deviceFlags;
static int released, nativeStarts;
static UINT adapters;
static uintptr_t fakeMethods[17];
static uintptr_t* vtable = fakeMethods;
static UINT WINAPI Count(IDirect3D9*) { return adapters; }
static ULONG WINAPI Release(IDirect3D9*) { ++released; return 0; }
static IDirect3D9* WINAPI Private(UINT) { return (IDirect3D9*)&vtable; }
static IDirect3D9* WINAPI Native(UINT) { ++nativeStarts; return nullptr; }
static FARPROC WINAPI Lookup(HMODULE, LPCSTR name) {
    return !strcmp(name, "Direct3DCreate9") ? (FARPROC)Private : nullptr;
}
static BOOL MonitorInfo(MONITORINFO* info) {
    if (!monitorFound) return FALSE;
    info->rcMonitor = {0, 0, 1280, 800};
    return TRUE;
}
#define LoadLibraryExW(...) ((HMODULE)2)
#define GetProcAddress Lookup
#define MonitorFromWindow(...) nullptr
#define GetMonitorInfoA(m, info) MonitorInfo(info)
#define SetWindowLongW(w, which, value) SetStyle(which, value)
#define SetWindowPos(...) (++moves, moved)
#include "../src/render/backend.cpp"
#undef SetWindowPos
#undef SetWindowLongW
#undef GetMonitorInfoA
#undef MonitorFromWindow
#undef GetProcAddress
#undef LoadLibraryExW
void ub::OnDevice(IDirect3DDevice9*) {}
HMODULE ub::Self() { return nullptr; }
ub::Module* ub::Registered(const char*) { return nullptr; }
static HRESULT WINAPI Device(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD flags, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**) {
    deviceFlags = flags;
    return D3DERR_NOTAVAILABLE;
}
int main() {
    fakeMethods[2] = (uintptr_t)Release;
    fakeMethods[4] = (uintptr_t)Count;
    fakeMethods[16] = (uintptr_t)Device;
    importedD3D = (HMODULE)1;
    oCreate9 = Native;
    strcpy_s(g_backend, "dxvk");
    wcscpy_s(g_path, L"unbound\\d3d9.dll");
    if (Create9(32) || released != 1 || nativeStarts != 1 || g_dxvk) return 4;
    adapters = 1;
    auto d = Create9(32);
    if (!d || released != 1 || nativeStarts != 1 || !g_dxvk) return 5;
    g_borderless = true;
    D3DPRESENT_PARAMETERS pp{};
    auto attempt = [&] { CreateDevice(d, 0, D3DDEVTYPE_HAL, (HWND)1, 0, &pp, nullptr); };
    attempt();
    if (styles || moves || deviceFlags) return 1;
    monitorFound = true;
    refuseStyle = GWL_STYLE;
    attempt();
    if (moves || deviceFlags || currentStyle != 123) return 6;
    refuseStyle = GWL_EXSTYLE;
    attempt();
    if (moves || deviceFlags || currentStyle != 123) return 7;
    refuseStyle = 0;
    attempt();
    if (moves != 1 || deviceFlags || currentStyle != 123 || currentExtended) return 2;
    moved = true;
    attempt();
    if (moves != 2 || deviceFlags != D3DCREATE_NOWINDOWCHANGES) return 3;
    puts("Renderer keeps window control on monitor and placement failures");
    return 0;
}
