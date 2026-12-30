// Device A, B, then A again, with different predecessors. No graphics hardware.
#define UB_DEVICE_TEST
#include "../src/core/core.h"
#include <cstdio>
constexpr DWORD g_sh_fullscreen_vs[]{0}, g_sh_motionblur_dither[]{0}, g_sh_uiblur_gather_safe[]{0};
constexpr DWORD g_sh_ao_downsample[]{0}, g_sh_ao_gtao[]{0}, g_sh_ao_blur[]{0}, g_sh_ao_apply[]{0};
#define Early PrecisionEarly
#include "../src/render/precision.cpp"
#undef Early
#include "../src/render/effects.cpp"
#include "../src/render/ambient.cpp"
static int fails, installs;
#define CHECK(x) do { if (!(x)) { ++fails; printf("FAIL %d %s\n", __LINE__, #x); } } while (0)
namespace ub {
bool fsrActive = false;
bool HdrWantsFloatBackBuffer() { return false; }
void OnHdrDeviceLost() {}
void OnHdrDeviceReady(IDirect3DDevice9*, HWND, bool, D3DFORMAT) {}
void OnHdrBeforePresent() {}
bool HookSlot(uintptr_t vt, unsigned off, uintptr_t expect, void* hook, void** original, const char*) {
    auto& slot = *(void**)(vt + off);
    if (expect && uintptr_t(slot) != expect) return false;
    CHECK(slot != hook);
    if (slot == hook) return false;
    *original = slot; slot = hook; ++installs;
    return true;
}
}
static int single, dual;
static void* resource[19], *object = resource;
static ULONG WINAPI Drop(void*) { return 1; }
static HRESULT WINAPI Level(void*, UINT, IDirect3DSurface9** s) { *s = (IDirect3DSurface9*)&object; return S_OK; }
static HRESULT WINAPI Texture(void*,UINT,UINT,UINT,DWORD,D3DFORMAT f,D3DPOOL,IDirect3DTexture9** tex,HANDLE*) {
    if (f == D3DFMT_R32F) ++single;
    if (f != D3DFMT_G32R32F) return E_FAIL; // stop before drawing
    ++dual; *tex = (IDirect3DTexture9*)&object; return S_OK;
}
static HRESULT WINAPI Shader(void*, const DWORD*, IDirect3DPixelShader9** p) { *p = (IDirect3DPixelShader9*)&object; return S_OK; }
static HRESULT WINAPI Query(void*, REFIID, void**) { return E_NOINTERFACE; }
static void __fastcall Update(void*,void*) {}
struct Stub {
    void* methods[119]{};
    void** table = methods;
    IDirect3DDevice9* device() { return (IDirect3DDevice9*)&table; }
    IDirect3D9* factory() { return (IDirect3D9*)&table; }
} devices[2], factories[2];
template<int K> HRESULT WINAPI Reset(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*) { return K; }
template<int K> HRESULT WINAPI Present(IDirect3DDevice9*,const RECT*,const RECT*,HWND,const RGNDATA*) { return K; }
template<int K> HRESULT WINAPI Create(IDirect3D9*,UINT,D3DDEVTYPE,HWND,DWORD,D3DPRESENT_PARAMETERS*,IDirect3DDevice9** out) {
    *out = devices[K].device(); return K;
}
int main() {
    resource[2] = (void*)Drop; resource[18] = (void*)Level;
    ub::oUpdateDev = Update;
    for (int i : {0,1}) {
        auto& t = devices[i].methods;
        t[16] = i ? (void*)Reset<1> : (void*)Reset<0>;
        t[17] = i ? (void*)Present<1> : (void*)Present<0>;
        t[23] = (void*)Texture; t[106] = (void*)Shader;
        factories[i].methods[0] = (void*)Query;
        factories[i].methods[16] = i ? (void*)Create<1> : (void*)Create<0>;
    }
    ub::ViewContext view{};
    view.rtW = view.rtH = view.bufW = view.bufH = 256;
    for (int i : {0,0,0,1,1}) { view.dev = devices[i].device(); OnPreFog(view); }
    CHECK(single == 2 && dual == 2);
    OnReset(); OnPreFog(view); OnReset();
    CHECK(single == 3 && dual == 3);
    auto watch = [](int i) {
        char rhi[32]{};
        auto f = factories[i].factory();
        ub::At<IDirect3D9*>(rhi,0x0c) = f;
        ub::HookUpdateDev(rhi,nullptr);
        IDirect3DDevice9* dev{};
        CHECK(f->CreateDevice(0,D3DDEVTYPE_HAL,nullptr,0,nullptr,&dev) == i && dev == devices[i].device());
        ub::EnsureDeviceResetHook(dev);
    };
    watch(0); watch(1);
    for (int i : {0,1}) {
        auto d = devices[i].device();
        CHECK(d->Reset(nullptr) == i);
        CHECK(d->Present(nullptr,nullptr,nullptr,nullptr) == i);
    }
    CHECK(installs == 8);
    watch(0);
    CHECK(installs == 8);
    printf("device failures %d, installs %d, depth attempts %d + %d\n", fails, installs, single, dual);
    return fails != 0;
}
