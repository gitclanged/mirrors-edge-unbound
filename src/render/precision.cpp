// High-precision render targets and dithering for SDR and HDR.
//
// Verified against MirrorsEdge.exe (1.0.1.0):
//   - SceneColorLDR during SDPG_PostProcess (DAT_01FFCBD0 == 1) already resolves to DefaultColorUI
//     (D3DFMT_A16B16G16R16F, created at 0xCEABFD).
//   - FilterColor (bloom/DOF, created at 0xCEA8EA / 0xCEA93C) is 16-bit UNORM (PF_A16B16G16R16 = 0x14),
//     clamping bright bloom highlights. Upgrading it to PF_FloatRGBA (0x0A = A16B16G16R16F) preserves
//     HDR bloom headroom and pairs with a NaN-safe TdUIBlurGather shader (0x12D6036) for AvgAlpha == 0.
//   - The viewport BackBuffer (0x18AF0D5) is A8R8G8B8 without dithering. On DXVK we unlock additional
//     formats via ID3D9VkExtInterface and upgrade the BackBuffer to A16B16G16R16F (or A2R10G10B10),
//     letting DXVK's existing present pass dither at the real Vulkan swapchain bit depth. On native
//     D3D9 we keep A8R8G8B8 and dither when writing the final 8-bit target (TdMotionBlur / TdToneMapping).
#include "../core/core.h"
#include "device_method.h"
#include <d3d9.h>
#include <algorithm>
#include <cmath>
#ifndef UB_DEVICE_TEST
#include "shaders/motionblur_dither.h"
#include "shaders/uiblur_gather_safe.h"
#endif

namespace ub {

// Settings read at startup from [Graphics] in unbound.ini (restart required).
bool  g_highPrecision  = true;
bool  g_dither         = true;
float g_ditherStrength = 1.0f;

// Hooks implemented in src/render/hdr.cpp.
bool HdrWantsFloatBackBuffer();
void OnHdrDeviceLost();
void OnHdrDeviceReady(IDirect3DDevice9* dev, HWND hwnd, bool isDxvk, D3DFORMAT bbFmt);
void OnHdrBeforePresent();

namespace {

// DXVK ID3D9VkExtInterface ({65b55086-e3e3-4c3e-b3a0-86815cce2c4c})
struct __declspec(uuid("65b55086-e3e3-4c3e-b3a0-86815cce2c4c")) ID3D9VkExtInterface : IUnknown {
    virtual void STDMETHODCALLTYPE UnlockAdditionalFormats() = 0;
};

using SetOutputConfig_t = void(__stdcall*)(float paperWhiteNits, int encodeMode, float ditherStrength);
using GetOutputStatus_t = int(__stdcall*)();

using UpdateDev_t     = void(__fastcall*)(void* rhi, void* edx);
using CreateDevice_t  = HRESULT(WINAPI*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using Reset_t         = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using Present_t       = HRESULT(WINAPI*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using CreateTex2D_t   = void*(__cdecl*)(void*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, void*);
using CreateSurf_t    = void*(__cdecl*)(void*, uint32_t, uint32_t, uint32_t, void*, uint32_t, const wchar_t*);
using DrawQuad_t      = void(__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                                       uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

constexpr uint32_t kPF_FloatRGBA    = 0x0A; // D3DFMT_A16B16G16R16F
constexpr uint32_t kPF_A16B16G16R16 = 0x14; // D3DFMT_A16B16G16R16

UpdateDev_t       oUpdateDev;
DeviceMethod<CreateDevice_t, 16> creation;
DeviceMethod<Reset_t, 16> reset;
DeviceMethod<Present_t, 17> present;

bool              g_dxvk;
bool              g_formatsUnlocked;
bool              g_filterIsFloat;
SetOutputConfig_t g_setOutputCfg;
GetOutputStatus_t g_getOutputStatus;

IDirect3DDevice9* g_device;
HWND              g_hwnd;
D3DFORMAT         g_bbFormat = D3DFMT_A8R8G8B8;

// Cached output config pushed to DXVK so runtime changes only call when dirty.
float             g_hdrPaperWhiteNits;
int               g_hdrEncodeMode;
float             g_pushedPaperWhite  = -1.0f;
int               g_pushedEncodeMode  = -1;
float             g_pushedDither      = -1.0f;

IDirect3DPixelShader9* g_uiBlurSafePS;
IDirect3DPixelShader9* g_mbDitherPS;
IDirect3DDevice9*      g_shaderDev;

float EffectiveDitherStrength() {
    if (!g_dither) return 0.0f;
    return std::clamp(g_ditherStrength, 0.0f, 2.0f);
}

void ReleaseShaders() {
    if (g_uiBlurSafePS) { g_uiBlurSafePS->Release(); g_uiBlurSafePS = nullptr; }
    if (g_mbDitherPS)   { g_mbDitherPS->Release();   g_mbDitherPS   = nullptr; }
    g_shaderDev = nullptr;
}

void EnsureShaderDevice(IDirect3DDevice9* dev) {
    if (g_shaderDev != dev) {
        ReleaseShaders();
        g_shaderDev = dev;
    }
}

void PushDxvkConfigIfDirty(bool force) {
    if (!g_setOutputCfg) return;
    float d = EffectiveDitherStrength();
    if (!force && g_pushedPaperWhite == g_hdrPaperWhiteNits
               && g_pushedEncodeMode == g_hdrEncodeMode
               && g_pushedDither     == d)
        return;
    g_pushedPaperWhite = g_hdrPaperWhiteNits;
    g_pushedEncodeMode = g_hdrEncodeMode;
    g_pushedDither     = d;
    g_setOutputCfg(g_hdrPaperWhiteNits, g_hdrEncodeMode, d);
}

void ProbeDxvk(IDirect3D9* d3d) {
    if (!d3d) return;
    ID3D9VkExtInterface* ext = nullptr;
    if (SUCCEEDED(d3d->QueryInterface(__uuidof(ID3D9VkExtInterface), (void**)&ext)) && ext) {
        if (!g_dxvk) {
            g_dxvk = true;
            HMODULE mod = nullptr;
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCSTR)(*(void**)d3d), &mod) && mod) {
                g_setOutputCfg    = (SetOutputConfig_t)GetProcAddress(mod, "DxvkOutputSetConfig");
                g_getOutputStatus = (GetOutputStatus_t)GetProcAddress(mod, "DxvkOutputGetStatus");
            }
            ub::Log("precision: DXVK detected, output extension %s", g_setOutputCfg ? "available" : "not in this DXVK build");
        }
        if (!g_formatsUnlocked && (g_highPrecision || HdrWantsFloatBackBuffer())) {
            ext->UnlockAdditionalFormats();
            g_formatsUnlocked = true;
            ub::Log("precision: unlocked DXVK additional backbuffer formats");
        }
        ext->Release();
    }
}

bool WantElevatedBackBuffer() {
    return g_dxvk && g_formatsUnlocked && (g_highPrecision || HdrWantsFloatBackBuffer());
}

HRESULT WINAPI HookReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    auto oReset = reset.Previous(dev);
    if (!oReset) return D3DERR_INVALIDCALL;
    ReleaseShaders();
    OnHdrDeviceLost();

    HRESULT hr = D3DERR_INVALIDCALL;
    D3DFORMAT chosen = pp ? pp->BackBufferFormat : D3DFMT_A8R8G8B8;

    if (pp && WantElevatedBackBuffer()) {
        D3DPRESENT_PARAMETERS mod = *pp;
        mod.BackBufferFormat = D3DFMT_A16B16G16R16F;
        hr = oReset(dev, &mod);
        if (SUCCEEDED(hr)) {
            chosen = D3DFMT_A16B16G16R16F;
        } else if (!HdrWantsFloatBackBuffer()) {
            mod = *pp;
            mod.BackBufferFormat = D3DFMT_A2R10G10B10;
            hr = oReset(dev, &mod);
            if (SUCCEEDED(hr)) chosen = D3DFMT_A2R10G10B10;
        }
    }
    if (FAILED(hr)) {
        hr = oReset(dev, pp);
        if (SUCCEEDED(hr) && pp) chosen = pp->BackBufferFormat;
    }

    if (SUCCEEDED(hr)) {
        g_device   = dev;
        g_bbFormat = chosen;
        if (pp && pp->hDeviceWindow) g_hwnd = pp->hDeviceWindow;
        ub::Log("precision: device reset ok, backbuffer format %d (%s)",
                (int)chosen, chosen == D3DFMT_A16B16G16R16F ? "FP16" : chosen == D3DFMT_A2R10G10B10 ? "10-bit" : "8-bit");
        PushDxvkConfigIfDirty(true);
        OnHdrDeviceReady(dev, g_hwnd, g_dxvk, g_bbFormat);
    }
    return hr;
}

HRESULT WINAPI HookPresent(IDirect3DDevice9* dev, const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* dirty) {
    auto oPresent = present.Previous(dev);
    if (!oPresent) return D3DERR_INVALIDCALL;
    PushDxvkConfigIfDirty(false);
    OnHdrBeforePresent();
    return oPresent(dev, src, dst, wnd, dirty);
}

HRESULT WINAPI HookCreateDevice(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND w, DWORD flags,
                                D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
    auto oCreateDevice = creation.Previous(d3d);
    if (!oCreateDevice) return D3DERR_INVALIDCALL;
    ProbeDxvk(d3d);

    HRESULT hr = D3DERR_INVALIDCALL;
    D3DFORMAT chosen = pp ? pp->BackBufferFormat : D3DFMT_A8R8G8B8;

    if (pp && WantElevatedBackBuffer()) {
        D3DPRESENT_PARAMETERS mod = *pp;
        mod.BackBufferFormat = D3DFMT_A16B16G16R16F;
        hr = oCreateDevice(d3d, adapter, type, w, flags, &mod, out);
        if (SUCCEEDED(hr)) {
            chosen = D3DFMT_A16B16G16R16F;
        } else if (!HdrWantsFloatBackBuffer()) {
            mod = *pp;
            mod.BackBufferFormat = D3DFMT_A2R10G10B10;
            hr = oCreateDevice(d3d, adapter, type, w, flags, &mod, out);
            if (SUCCEEDED(hr)) chosen = D3DFMT_A2R10G10B10;
        }
    }
    if (FAILED(hr)) {
        hr = oCreateDevice(d3d, adapter, type, w, flags, pp, out);
        if (SUCCEEDED(hr) && pp) chosen = pp->BackBufferFormat;
    }

    if (SUCCEEDED(hr) && out && *out) {
        g_device   = *out;
        g_bbFormat = chosen;
        g_hwnd     = (pp && pp->hDeviceWindow) ? pp->hDeviceWindow : w;

        reset.Install(g_device, HookReset, "device reset");
        present.Install(g_device, HookPresent, "precision device present");
        ub::Log("precision: backbuffer format %d (%s), dither %s (strength %.2f)",
                (int)chosen, chosen == D3DFMT_A16B16G16R16F ? "FP16" : chosen == D3DFMT_A2R10G10B10 ? "10-bit" : "8-bit",
                g_dither ? "on" : "off", EffectiveDitherStrength());
        PushDxvkConfigIfDirty(true);
        OnHdrDeviceReady(g_device, g_hwnd, g_dxvk, g_bbFormat);
    }
    return hr;
}

void __fastcall HookUpdateDev(void* rhi, void* edx) {
    if (rhi) {
        IDirect3D9* d3d = ub::At<IDirect3D9*>(rhi, 0x0C);
        if (d3d) {
            ProbeDxvk(d3d);
            creation.Install(d3d, HookCreateDevice, "precision device creation");
        }
    }
    oUpdateDev(rhi, edx);
}

// 0xCEA8EA: FilterColor RHICreateTexture2D wrapper (7 __cdecl args).
void* __cdecl CreateFilterTex(void* out, uint32_t w, uint32_t h, uint32_t fmt, uint32_t mips, uint32_t flags, void* info) {
    bool useFloat = g_highPrecision
                 && fmt == kPF_A16B16G16R16
                 && ub::Global<int>(0x1FFA774) != 0   // GSystemSettings.FloatingPointRenderTargets
                 && ub::Global<int>(0x1F67604) != 0;  // FP16 bilinear filter support
    g_filterIsFloat = useFloat;
    if (useFloat) {
        fmt = kPF_FloatRGBA;
        ub::Log("precision: FilterColor %ux%u upgraded to PF_FloatRGBA (FP16)", w, h);
    }
    return ((CreateTex2D_t)0x4031A0)(out, w, h, fmt, mips, flags, info);
}

// 0xCEA93C: FilterColor RHICreateTargetableSurface wrapper (7 __cdecl args).
void* __cdecl CreateFilterSurf(void* out, uint32_t w, uint32_t h, uint32_t fmt, void* tex, uint32_t flags, const wchar_t* name) {
    if (g_filterIsFloat && fmt == kPF_A16B16G16R16)
        fmt = kPF_FloatRGBA;
    return ((CreateSurf_t)0x403290)(out, w, h, fmt, tex, flags, name);
}

// 0x12D6036: TdUIBlurGather draw call. Guards 0/0 NaN when FilterColor is FP16.
void __cdecl DrawUiBlurGather(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5,
                              uint32_t a6, uint32_t a7, uint32_t a8, uint32_t a9, uint32_t a10, uint32_t a11) {
    auto orig = (DrawQuad_t)0x10C5B30;
    if (!g_filterIsFloat || ub::Global<int>(0x1FFA330) != 0) {
        orig(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
        return;
    }
    IDirect3DDevice9* dev = ub::Global<IDirect3DDevice9*>(0x2079CCC);
    if (!dev) {
        orig(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
        return;
    }
    EnsureShaderDevice(dev);
    if (!g_uiBlurSafePS)
        dev->CreatePixelShader((const DWORD*)g_sh_uiblur_gather_safe, &g_uiBlurSafePS);
    if (!g_uiBlurSafePS) {
        orig(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
        return;
    }
    IDirect3DPixelShader9* prevPS = nullptr;
    dev->GetPixelShader(&prevPS);
    dev->SetPixelShader(g_uiBlurSafePS);
    orig(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
    dev->SetPixelShader(prevPS);
    if (prevPS) prevPS->Release();
}

// 0x12D5161: TdMotionBlur draw call. Only swaps on native D3D9 8-bit backbuffer with dithering enabled.
void __cdecl DrawMotionBlur(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5,
                            uint32_t a6, uint32_t a7, uint32_t a8, uint32_t a9, uint32_t a10, uint32_t a11) {
    auto orig = (DrawQuad_t)0x12CE8E0;
    float ditherStrength = EffectiveDitherStrength();
    if (g_dxvk || ditherStrength <= 0.0f || ub::Global<int>(0x1FFA330) != 0) {
        orig(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
        return;
    }
    IDirect3DDevice9* dev = ub::Global<IDirect3DDevice9*>(0x2079CCC);
    if (!dev) {
        orig(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
        return;
    }
    EnsureShaderDevice(dev);
    if (!g_mbDitherPS)
        dev->CreatePixelShader((const DWORD*)g_sh_motionblur_dither, &g_mbDitherPS);
    if (!g_mbDitherPS) {
        orig(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
        return;
    }
    IDirect3DPixelShader9* prevPS = nullptr;
    float prevC16[4] = {};
    dev->GetPixelShader(&prevPS);
    dev->GetPixelShaderConstantF(16, prevC16, 1);

    float params[4] = { ditherStrength / 255.0f, 0.0f, 0.0f, 0.0f };
    dev->SetPixelShader(g_mbDitherPS);
    dev->SetPixelShaderConstantF(16, params, 1);
    orig(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);

    dev->SetPixelShaderConstantF(16, prevC16, 1);
    dev->SetPixelShader(prevPS);
    if (prevPS) prevPS->Release();
}

bool Early() {
    g_highPrecision  = ub::CfgBool("Graphics", "HighPrecision", true);
    g_dither         = ub::CfgBool("Graphics", "Dither", true);
    g_ditherStrength = std::clamp(ub::CfgFloat("Graphics", "DitherStrength", 1.0f), 0.0f, 2.0f);

    bool ok = true;
    ok &= ub::HookFn(0x18AEF20, (void*)HookUpdateDev, (void**)&oUpdateDev,
                     "\x6A\xFF\x68\x34\x32\xA3\x01\x64\xA1\x00\x00\x00\x00", 13, "D3D9 device setup");
    ok &= ub::PatchCall(0xCEA8EA,  0x4031A0,  (void*)CreateFilterTex,  "FilterColor texture format");
    ok &= ub::PatchCall(0xCEA93C,  0x403290,  (void*)CreateFilterSurf, "FilterColor surface format");
    ok &= ub::PatchCall(0x12D6036, 0x10C5B30, (void*)DrawUiBlurGather, "UI blur gather FP16 NaN guard");
    ok &= ub::PatchCall(0x12D5161, 0x12CE8E0, (void*)DrawMotionBlur,   "MotionBlur native 8-bit dither");
    return ok;
}

} // namespace

bool PrecisionIsDxvk() { return g_dxvk; }
D3DFORMAT PrecisionBackBufferFormat() { return g_bbFormat; }
bool PrecisionHasDxvkOutput() { return g_setOutputCfg != nullptr; }
float PrecisionNativeDitherStep8() { return g_dxvk ? 0.0f : (EffectiveDitherStrength() / 255.0f); }

void PrecisionPushDxvkOutput(float paperWhiteNits, int encodeMode) {
    g_hdrPaperWhiteNits = paperWhiteNits;
    g_hdrEncodeMode     = encodeMode;
    PushDxvkConfigIfDirty(false);
}

int PrecisionGetDxvkOutputStatus() {
    return g_getOutputStatus ? g_getOutputStatus() : 0;
}

void PrecisionSyncRuntime() {
    PushDxvkConfigIfDirty(false);
}

} // namespace ub

UB_MODULE(precision, "Precision", ub::Early, nullptr, nullptr, nullptr);
