// Runs our own drawing on the finished picture, for whichever way the game shows it.
#include "../core/core.h"
#include "device_method.h"
#include "present.h"

namespace {
using Present_t = HRESULT(WINAPI*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using SwapPresent_t = HRESULT(WINAPI*)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);
ub::DeviceMethod<Present_t, 17> devicePresent;
ub::DeviceMethod<SwapPresent_t, 3> swapPresent;
thread_local bool t_inside;       // some runtimes call one from the other

ub::slow::History presentFrames;
void BeginPicture() {
    const double now = ub::Now();
    auto& w = ub::Shared().watch;
    ub::Shared().presentTimes.Begin(w.pictures.Sample(w.ticks, w.window, now, presentFrames.Sample(now), true));
}
void EndPresent(double began) {
    ub::Shared().presentTimes.End(unsigned((ub::Now() - began) * 1e6));
}

void Finished(IDirect3DDevice9* d, IDirect3DSwapChain9* s) {
    ub::slow::Scope step(ub::Shared().watch.render, "counter and capture");
    const auto& callbacks = ub::Shared();
    if (!(callbacks.wantsShots && callbacks.wantsShots()) &&
        !(callbacks.wantsCounter && callbacks.wantsCounter())) return;
    IDirect3DSurface9* bb;
    if (FAILED(s ? s->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb) : d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    if (callbacks.saveShot) callbacks.saveShot(d, bb);
    if (callbacks.drawCounter) callbacks.drawCounter(d, bb);
    bb->Release();
}
HRESULT WINAPI HookPresent(IDirect3DDevice9* d, const RECT* a, const RECT* b, HWND w, const RGNDATA* g) {
    auto oPresent = devicePresent.Previous(d);
    if (!oPresent) return D3DERR_INVALIDCALL;
    if (t_inside) return oPresent(d, a, b, w, g);
    ub::slow::Scope step(ub::Shared().watch.render, "D3D9 Present");
    t_inside = true; ++ub::Shared().presents; BeginPicture(); Finished(d, nullptr); if (ub::Shared().onPresent) ub::Shared().onPresent(d, false);
    const double began = ub::Now();
    HRESULT r = oPresent(d, a, b, w, g);
    EndPresent(began);
    if (ub::Shared().onPresent) ub::Shared().onPresent(d, true); t_inside = false; return r;
}
HRESULT WINAPI HookSwapPresent(IDirect3DSwapChain9* s, const RECT* a, const RECT* b, HWND w, const RGNDATA* g, DWORD f) {
    auto oSwapPresent = swapPresent.Previous(s);
    if (!oSwapPresent) return D3DERR_INVALIDCALL;
    IDirect3DDevice9* d;
    if (t_inside || FAILED(s->GetDevice(&d))) return oSwapPresent(s, a, b, w, g, f);
    ub::slow::Scope step(ub::Shared().watch.render, "swap chain Present");
    t_inside = true; ++ub::Shared().presents; BeginPicture(); Finished(d, s); if (ub::Shared().onPresent) ub::Shared().onPresent(d, false); d->Release();
    const double began = ub::Now();
    HRESULT r = oSwapPresent(s, a, b, w, g, f);
    EndPresent(began);
    if (ub::Shared().onPresent) ub::Shared().onPresent(nullptr, true); t_inside = false; return r;
}
} // namespace
namespace ub {
void OnDevice(IDirect3DDevice9* d) {
    if (Shared().newDevice) Shared().newDevice(d);
    devicePresent.Install(d, HookPresent, "device present");
    IDirect3DSwapChain9* s;
    if (SUCCEEDED(d->GetSwapChain(0, &s))) {
        swapPresent.Install(s, HookSwapPresent, "swap chain present");
        s->Release();
    }
}
}
