// Which Direct3D 9 implementation the game talks to.
//   native  the Windows runtime and the graphics driver's own D3D9
//   dxvk    D3D9 on Vulkan, loaded from <this folder>\unbound\d3d9.dll (or the path in [Render] DxvkPath)
//   on12    Microsoft's D3D9 on D3D12 layer, part of Windows
// The library is loaded when the game creates its device interface, never inside DllMain.
#include "../core/core.h"
#include "device_method.h"
#include "../core/paths.h"
#include <cstring>
#include <cwchar>

#include <d3d9.h>
namespace ub { void OnDevice(IDirect3DDevice9* d); }
namespace {
using Create9_t = IDirect3D9*(WINAPI*)(UINT);
Create9_t oCreate9;
HMODULE importedD3D;
char g_backend[16]; ub::paths::Path g_path; bool g_borderless, g_dxvk, g_antiLag;
void(__stdcall* g_antiLagDisable)();
void(__stdcall* g_antiLagInput)(); int(__stdcall* g_antiLagStatus)();

struct On12Args { BOOL enable; IUnknown* device; IUnknown* queues[2]; UINT numQueues, nodeMask; };
using Create9On12_t = IDirect3D9*(WINAPI*)(UINT, On12Args*, UINT);

// DXVK puts a full screen window above all others each time it starts or resets, and with D3DCREATE_NOWINDOWCHANGES it never takes that back:
// another program would stay hidden behind the game. Asynchronous, because the render thread may be here while the game thread waits for it.
void NotOnTop(HWND w) { SetWindowPos(w, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS); }
HWND g_window;                                                                     // only when the window is ours to place (Borderless)
using Reset_t = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
ub::DeviceMethod<Reset_t, 16> reset;
HRESULT WINAPI Reset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* pp) {
    auto oReset = reset.Previous(d);
    if (!oReset) return D3DERR_INVALIDCALL;
    HRESULT hr;
    if (auto* step = ub::Shared().watch.Here()) {
        ub::slow::Scope in(*step, "D3D9 Reset");
        hr = oReset(d, pp);
    } else hr = oReset(d, pp);
    static HRESULT said = 1;                         // a lost device is asked again and again
    ub::Shared().vsync = !(pp->PresentationInterval & D3DPRESENT_INTERVAL_IMMEDIATE);
    if (SUCCEEDED(hr) || hr != said) ub::Log("device reset: %ux%u, %s, vertical sync %s, result %08lX", pp->BackBufferWidth, pp->BackBufferHeight, pp->Windowed ? "window" : "full screen", ub::Shared().vsync ? "on" : "off", hr);
    said = hr;
    if (SUCCEEDED(hr) && !pp->Windowed && g_window) NotOnTop(pp->hDeviceWindow ? pp->hDeviceWindow : g_window);
    return hr;
}

using CreateDevice_t = HRESULT(WINAPI*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
ub::DeviceMethod<CreateDevice_t, 16> creation;
bool FillMonitor(HWND win) {
    MONITORINFO m{ sizeof m };
    if (!win || !GetMonitorInfoA(MonitorFromWindow(win, MONITOR_DEFAULTTOPRIMARY), &m)) return false;
    const RECT& r = m.rcMonitor;
    if (r.right <= r.left || r.bottom <= r.top) return false;
    // A zero previous style is valid. Leave placement to the renderer on failure.
    SetLastError(0);
    LONG style = SetWindowLongW(win, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    if (!style && GetLastError()) return false;
    SetLastError(0);
    LONG extended = SetWindowLongW(win, GWL_EXSTYLE, WS_EX_APPWINDOW);
    if (extended || !GetLastError()) {
        if (SetWindowPos(win, HWND_NOTOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW))
            return true;
        SetWindowLongW(win, GWL_EXSTYLE, extended);
    }
    SetWindowLongW(win, GWL_STYLE, style);
    return false;
}
HRESULT WINAPI CreateDevice(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND w, DWORD flags, D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
    // DXVK shows "full screen" as a borderless window on the flip path, with the game's brightness curve still applied. This flag keeps it
    // from minimising the window when another program is clicked. The game's window has to fill the screen by itself then.
    if (g_borderless && g_dxvk && !pp->Windowed && FillMonitor(pp->hDeviceWindow ? pp->hDeviceWindow : w))
        flags |= D3DCREATE_NOWINDOWCHANGES;
    auto oCreateDevice = creation.Previous(d3d);
    if (!oCreateDevice) return D3DERR_INVALIDCALL;
    HRESULT hr = oCreateDevice(d3d, adapter, type, w, flags, pp, out);
    ub::Log("device: %ux%u, %s, format %d, %u back buffer(s), swap effect %d, samples %d, interval %08X, flags %08lX, result %08lX", pp->BackBufferWidth, pp->BackBufferHeight,
            pp->Windowed ? "window" : "full screen", pp->BackBufferFormat, pp->BackBufferCount, pp->SwapEffect, pp->MultiSampleType, pp->PresentationInterval, flags, hr);
    ub::Shared().vsync = !(pp->PresentationInterval & D3DPRESENT_INTERVAL_IMMEDIATE);
    if (SUCCEEDED(hr) && out && *out) {
        ub::Shared().watch.window.game.store(pp->hDeviceWindow ? pp->hDeviceWindow : w, std::memory_order_relaxed);
        if (!g_antiLag && g_antiLagDisable) g_antiLagDisable();
        ub::OnDevice(*out);
        reset.Install(*out, Reset, "device reset");     // always: it also says whether vertical sync is on
        if (flags & D3DCREATE_NOWINDOWCHANGES && g_borderless && g_dxvk) {
            g_window = pp->hDeviceWindow ? pp->hDeviceWindow : w; if (!pp->Windowed) NotOnTop(g_window);
        }
    }
    return hr;
}

// Vertical Sync of the options page. The game only writes the new value down (0x129E050 to 0xB331A0). The device takes it when it is made or reset, so
// stock shows it after the next change of the window or the next lost device, and with DXVK the device is never lost. RhiTick is the game's own tick of the
// renderer, once per picture on the game thread after the engine's tick, and resets a lost device. So a device that differs from the settings is reported
// as lost there, and everything else goes the way of a change of resolution. One reset per change: if it does not bring the value, it is not tried again.
bool LevelLoads() {
    void *world = ub::Global<void*>(0x1FFBCA4), *engine = ub::Global<void*>(0x1FF8B20), *level = world ? ub::At<void*>(world, 0x50) : nullptr;
    void* info = level && ub::At<int>(level, 0x40) > 0 ? *ub::At<void**>(level, 0x3C) : nullptr;
    return !info || !engine || ub::At<unsigned>(engine, 0x454) & 1 || ub::Global<int>(0x1FFB250) || (ub::At<unsigned>(info, 0x1D0) & 0x182300) != 0x200;   // as in rate/loading.cpp and scale.cpp
}
using RhiTick_t = void(__fastcall*)(void*, void*, float);
RhiTick_t oRhiTick;
void __fastcall RhiTick(void* rhi, void* edx, float dt) {
    ub::slow::Scope step(ub::Shared().watch.game, "RHI tick");
    static bool asked; const bool wanted = ub::Global<int>(0x1FFA88C) != 0;         // GSystemSettings.UseVsync
    if (wanted == ub::Shared().vsync) asked = false;
    // +0x10 the device, +0x28 it is lost: then the reset is coming anyway and takes the new value. Without the focus the game does not reset.
    else if (!asked && ub::At<void*>(rhi, 0x10) && !ub::At<int>(rhi, 0x28) && GetFocus() && !LevelLoads()) {
        asked = true; ub::Log("vertical sync %s: resetting the device", wanted ? "on" : "off"); ub::At<int>(rhi, 0x28) = 1;
    }
    oRhiTick(rhi, edx, dt);
}
IDirect3D9* Watch(IDirect3D9* d) {
    creation.Install(d, CreateDevice, "device creation");
    return d;
}

bool BesideGame(HMODULE module) {
    ub::paths::Path exe, dll;
    DWORD n = GetModuleFileNameW(nullptr, exe, _countof(exe));
    DWORD m = GetModuleFileNameW(module, dll, _countof(dll));
    if (!n || n >= _countof(exe) || !m || m >= _countof(dll)) return false;
    auto a = wcsrchr(exe, L'\\'), b = wcsrchr(dll, L'\\');
    return a && b && a - exe == b - dll && !_wcsnicmp(exe, dll, a - exe + 1);
}

IDirect3D9* WINAPI Create9(UINT sdk) {
    // The game asks twice during startup. Keep both calls, report each finding once.
    static std::atomic<bool> loggedProxy{}, loggedNative{};
    if (BesideGame(importedD3D) && !loggedProxy.exchange(true)) ub::Log("renderer: game-folder d3d9.dll present, Backend=native goes through its Direct3DCreate9");
    const bool dxvk = !_stricmp(g_backend, "dxvk") && *g_path;
    const bool on12 = !_stricmp(g_backend, "on12");
    DWORD dxvkError = 0;
    if (dxvk) {
        if (!GetEnvironmentVariableA("DXVK_LOG_PATH", nullptr, 0)) SetEnvironmentVariableA("DXVK_LOG_PATH", "none");  // no log file of its own in the game folder
        HMODULE m = LoadLibraryExW(g_path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        // The game's local proxy belongs to the native route.
        auto f = m && m != importedD3D ? (Create9_t)GetProcAddress(m, "Direct3DCreate9") : nullptr;
        IDirect3D9* d = f ? f(sdk) : nullptr;
        // DXVK can return a valid interface even when it found no usable display.
        if (d && !d->GetAdapterCount()) {
            d->Release();
            dxvkError = ERROR_DEVICE_NOT_AVAILABLE;
        } else if (d) {
            g_dxvk = true; ub::Log("renderer: DXVK (%s)", ub::paths::Utf8(g_path).text);
            {                                                                       // only in our own DXVK build
                g_antiLagDisable = (void(__stdcall*)())GetProcAddress(m, "DxvkAntiLagDisable");
                g_antiLagInput = (void(__stdcall*)())GetProcAddress(m, "DxvkAntiLagInput"); g_antiLagStatus = (int(__stdcall*)())GetProcAddress(m, "DxvkAntiLagStatus");
                if (auto times = (const void*(__stdcall*)())GetProcAddress(m, "DxvkPaceTimes")) ub::Shared().paceTimes = times();
                ub::Log("Anti-Lag 2: %s", g_antiLagInput ? "available" : "not in this DXVK build");
            }
            return Watch(d);
        } else dxvkError = GetLastError();
    } else if (on12) {
        auto f = (Create9On12_t)GetProcAddress(importedD3D, "Direct3DCreate9On12");
        On12Args a{}; a.enable = TRUE;
        if (IDirect3D9* d = f ? f(sdk, &a, 1) : nullptr) { ub::Log("renderer: D3D9 on D3D12"); return Watch(d); }
    }
    if (!loggedNative.exchange(true)) {
        if (dxvk)
            ub::Log("renderer: DXVK did not start (%s, error %lu), using the native one", ub::paths::Utf8(g_path).text, dxvkError);
        else if (on12)
            ub::Log("renderer: D3D9 on D3D12 did not start, using the native one");
        ub::Log("renderer: native D3D9");
    }
    return Watch(oCreate9(sdk));
}
bool Early() {
    ub::CfgStr("Render", "Backend", "dxvk", g_backend, sizeof g_backend);
    g_borderless = ub::CfgBool("Render", "Borderless", true); g_antiLag = ub::CfgBool("Render", "AntiLag", true);
    char value[ub::paths::capacity * 3];
    ub::CfgStr("Render", "DxvkPath", "", value, sizeof value);
    ub::paths::Path chosen;
    if (*value ? !ub::paths::Wide(chosen, value) || !ub::paths::Full(g_path, chosen)
               : !ub::paths::Beside(g_path, ub::Self(), L"unbound\\d3d9.dll")) {
        g_path[0] = 0;
        ub::Log("renderer: DXVK path unavailable, using native Direct3D");
    }
    if (memcmp((void*)0x18AF0AC, "\xA1\x8C\xA8\xFF\x01", 5)) ub::Log("SKIP vertical sync at once: the reset does not read the setting at 018AF0AC");
    else ub::HookFn(0x18B99B0, (void*)RhiTick, (void**)&oRhiTick, "\x83\x79\x28\x00\x74\x05\xE8", 7, "vertical sync at once");
    // The only D3D9 import in 1.0.1.0. Accept the export of the DLL Windows
    // resolved (including a local proxy), but leave a changed IAT slot alone.
    importedD3D = GetModuleHandleW(L"d3d9.dll");
    auto expected = importedD3D ? GetProcAddress(importedD3D, "Direct3DCreate9") : nullptr;
    if (!expected) ub::Log("SKIP Direct3DCreate9: no D3D9 export");
    else ub::HookSlot(0x1A8BC3C, 0, (uintptr_t)expected, (void*)Create9, (void**)&oCreate9, "Direct3DCreate9");
    return true;
}
} // namespace
namespace ub {
bool UsingDxvk() { return g_dxvk; }
bool HasVulkanFile() {
    if (g_dxvk) return true;                        // loaded, however the path was written
    const DWORD attr = GetFileAttributesW(g_path);  // honors [Render] DxvkPath
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}
}
void ub::BeforeInput() {
    if (!g_antiLagInput || !g_antiLag) return;
    g_antiLagInput();
    static int frames; if (g_antiLagStatus && ++frames == 600) ub::Log("Anti-Lag 2 status: %d (1 supported, 2 on, 4 markers arriving)", g_antiLagStatus());
}
static void Ready() {
    auto rate = ub::Registered("Rate");
    if (rate && rate->on && g_antiLagInput && g_antiLagDisable)
        ub::RegisterMenuSetting("Render", "AntiLag", [](const char* v) {
            g_antiLag = *v != '0';
            if (!g_antiLag) g_antiLagDisable();
        });
}
UB_MODULE(backend, "Renderer", Early, Ready, nullptr, nullptr);
