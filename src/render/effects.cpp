// Shared D3D9 post-process infrastructure: hooks FSceneRenderer::Render on the render thread,
// extracts active view geometry/targets/sun direction, manages full-screen triangle draws,
// manual minimal state save/restore, and device-reset / teardown resource cleanup.
#include "effects.h"
#include "smoothing.h"
#include "../core/core.h"
#include "device_method.h"
#ifndef UB_DEVICE_TEST
#include "shaders/fullscreen_vs.h"
#endif
#include <algorithm>
#include <cmath>

namespace ub {


// ---- Engine globals & offsets (MirrorsEdge.exe 1.0.1.0, verified in disassembly) ----
namespace {
constexpr uintptr_t kAddrGRHI              = 0x01FF8AF0; // FD3D9DynamicRHI*
constexpr uintptr_t kAddrBufferSizeX       = 0x01FFCC1C; // GSceneRenderTargets.BufferSizeX
constexpr uintptr_t kAddrBufferSizeY       = 0x01FFCC20; // GSceneRenderTargets.BufferSizeY
constexpr uintptr_t kAddrSceneColorTex     = 0x01FFCC58; // GSceneRenderTargets.RenderTargets[SceneColor].Texture
constexpr uintptr_t kAddrSceneColorSurf    = 0x01FFCC5C; // GSceneRenderTargets.RenderTargets[SceneColor].Surface
constexpr uintptr_t kAddrDefaultColorUITex = 0x01FFCD84; // GSceneRenderTargets.DefaultColorUI Texture
constexpr uintptr_t kAddrMaxMultisamples   = 0x01FFA8BC; // GSystemSettings.MaxMultisamples
constexpr uintptr_t kAddrTdSunHaze         = 0x01FFA75C; // GSystemSettings.TdSunHaze
constexpr uintptr_t kVtableTdDirHazeProxy  = 0x01D2CCA4; // FTdDirectionalHazePostProcessSceneProxy vtable
constexpr uintptr_t kVtableDirLightInfo    = 0x01C9CC88; // FDirectionalLightSceneInfo vtable

constexpr uintptr_t kCallPreTransPP        = 0x00CE743A; // call 0x00CD9DD0 inside FSceneRenderer::Render
constexpr uintptr_t kTargetPreTransPP      = 0x00CD9DD0; // FSceneRenderer::RenderPostProcessEffects
constexpr uintptr_t kCallOcclusionFinish   = 0x00CE763F; // call 0x00CE67A0 after RenderFinish loop
constexpr uintptr_t kTargetOcclusionFinish = 0x00CE67A0; // FSceneRenderer::RenderOcclusionQueries
constexpr uintptr_t kFnReleaseDynamicRHI   = 0x00CEA330; // FSceneRenderTargets::ReleaseDynamicRHI

constexpr uint32_t kShowLighting           = 0x00001000u; // EShowFlags SHOW_Lighting
constexpr unsigned kViewStride             = 0x790u;

struct FullscreenVertex { float x, y, u, v; };

constexpr int kMaxEffects = 16;
EffectHooks g_effects[kMaxEffects];
int g_numEffects = 0;

CRITICAL_SECTION g_resLock;
bool g_lockInit = false;

// Shared full-screen triangle resources (owned by g_sharedDev, released on reset/device change).
IDirect3DDevice9*            g_sharedDev = nullptr;
IDirect3DVertexShader9*      g_fsVS      = nullptr;
IDirect3DVertexDeclaration9* g_fsVDecl   = nullptr;
IDirect3DVertexBuffer9*      g_fsVB      = nullptr;

using Reset_t = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
DeviceMethod<Reset_t, 16> deviceReset;

IDirect3DTexture9* g_depthTex = nullptr; IDirect3DDevice9* g_depthDev = nullptr; UINT g_depthW = 0, g_depthH = 0;

void ReleaseShared() {
    if (g_depthTex) { g_depthTex->Release(); g_depthTex = nullptr; }
    g_depthDev = nullptr;
    if (g_fsVB)    { g_fsVB->Release();    g_fsVB    = nullptr; }
    if (g_fsVDecl) { g_fsVDecl->Release(); g_fsVDecl = nullptr; }
    if (g_fsVS)    { g_fsVS->Release();    g_fsVS    = nullptr; }
    g_sharedDev = nullptr;
}

void ReleaseAllEffects() {
    if (g_lockInit) EnterCriticalSection(&g_resLock);
    for (int i = 0; i < g_numEffects; ++i) {
        if (g_effects[i].onReset) g_effects[i].onReset();
    }
    ReleaseShared();
    if (g_lockInit) LeaveCriticalSection(&g_resLock);
}

// The game keeps the scene's depth in a surface (FD3D9DynamicRHI::CreateTargetableSurface, 0x18B85C0) that shaders cannot read. A texture with the same
// 24 bits and stencil under the name INTZ can be read, and its surface serves the game just as well. That saves CopySceneDepth() its copy. Only the
// surface that has the size of the scene and no multisampling, which such a texture cannot have: with MaxMultisamples above 1 the copy stays.
constexpr D3DFORMAT kReadableDepth = (D3DFORMAT)MAKEFOURCC('I', 'N', 'T', 'Z');
using CreateDepth_t = HRESULT(WINAPI*)(IDirect3DDevice9*, UINT, UINT, D3DFORMAT, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9**, HANDLE*);
DeviceMethod<CreateDepth_t, 29> createDepth;
HRESULT WINAPI HookCreateDepth(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE samples, DWORD quality, BOOL discard, IDirect3DSurface9** out, HANDLE* shared) {
    if (out && !shared && f == D3DFMT_D24S8 && samples == D3DMULTISAMPLE_NONE && w >= 100 && w == Global<UINT>(kAddrBufferSizeX) && h == Global<UINT>(kAddrBufferSizeY)) {
        IDirect3DTexture9* tex = nullptr; HRESULT hr = d->CreateTexture(w, h, 1, D3DUSAGE_DEPTHSTENCIL, kReadableDepth, D3DPOOL_DEFAULT, &tex, nullptr);
        if (SUCCEEDED(hr)) { hr = tex->GetSurfaceLevel(0, out); tex->Release(); }                            // the surface keeps its texture alive
        ub::EffectNote("effects: scene depth %dx%d made readable, result %X", (int)w, (int)h, (int)hr);
        if (SUCCEEDED(hr)) return hr;
    }
    auto oCreateDepth = createDepth.Previous(d);
    if (!oCreateDepth) return D3DERR_INVALIDCALL;
    return oCreateDepth(d, w, h, f, samples, quality, discard, out, shared);
}

HRESULT WINAPI HookDeviceReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    ReleaseAllEffects();
    auto previous = deviceReset.Previous(dev);
    return previous ? previous(dev, pp) : D3DERR_INVALIDCALL;
}

void EnsureDeviceResetHook(IDirect3DDevice9* dev) {
    deviceReset.Install(dev, HookDeviceReset, "IDirect3DDevice9::Reset");
}

void CheckDeviceChange(IDirect3DDevice9* dev) {
    if (g_sharedDev && g_sharedDev != dev) {
        ReleaseAllEffects();
    }
    EnsureDeviceResetHook(dev);
}

bool EnsureShared(IDirect3DDevice9* dev) {
    if (g_sharedDev == dev && g_fsVS && g_fsVDecl && g_fsVB) return true;
    ReleaseShared();
    if (!dev) return false;

    if (FAILED(dev->CreateVertexShader((const DWORD*)g_sh_fullscreen_vs, &g_fsVS))) {
        ReleaseShared();
        return false;
    }

    static const D3DVERTEXELEMENT9 kElems[] = {
        { 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 8, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        D3DDECL_END()
    };
    if (FAILED(dev->CreateVertexDeclaration(kElems, &g_fsVDecl))) {
        ReleaseShared();
        return false;
    }

    if (FAILED(dev->CreateVertexBuffer(3 * sizeof(FullscreenVertex), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &g_fsVB, nullptr))) {
        ReleaseShared();
        return false;
    }
    void* ptr = nullptr;
    if (FAILED(g_fsVB->Lock(0, 0, &ptr, 0))) {
        ReleaseShared();
        return false;
    }
    static const FullscreenVertex kTri[3] = {
        { -1.0f,  1.0f, 0.0f, 0.0f },
        {  3.0f,  1.0f, 2.0f, 0.0f },
        { -1.0f, -3.0f, 0.0f, 2.0f },
    };
    memcpy(ptr, kTri, sizeof(kTri));
    g_fsVB->Unlock();

    g_sharedDev = dev;
    return true;
}

IDirect3DDevice9* GetD3DDevice() {
    void* rhi = Global<void*>(kAddrGRHI);
    return rhi ? At<IDirect3DDevice9*>(rhi, 0x10) : nullptr;
}

// Extract underlying D3D9 texture/surface from UE3 FRHITexture2D* / FRHISurface* (offset -4 from RHI interface ptr).
inline IDirect3DTexture9* RhiToTex(void* rhiTex) {
    return rhiTex ? *(IDirect3DTexture9**)((char*)rhiTex - 4) : nullptr;
}
inline IDirect3DSurface9* RhiToSurf(void* rhiSurf) {
    return rhiSurf ? *(IDirect3DSurface9**)((char*)rhiSurf - 4) : nullptr;
}

// Extract outdoor sun direction in UE3 view space from FTdDirectionalHazePostProcessSceneProxy (0x12D3CF0),
// or fallback to FDirectionalLightSceneInfo in FScene::Lights when TdSunHaze is disabled.
bool ExtractSunViewDir(const void* sceneRenderer, const char* view, float outDir[3]) {
    float wx = 0.0f, wy = 0.0f, wz = 0.0f;
    bool found = false;

    // Primary source: FTdDirectionalHazePostProcessSceneProxy in View.PostProcessProxies (+0x720, count +0x724).
    // Mirror's Edge places directional haze volumes in outdoor sunlit zones and disables them indoors.
    void* const* proxies = At<void* const*>(view, 0x720);
    int numProxies = At<int>(view, 0x724);
    if (proxies && numProxies > 0 && numProxies <= 64) {
        for (int i = 0; i < numProxies; ++i) {
            const void* p = proxies[i];
            if (!p || *(const uintptr_t*)p != kVtableTdDirHazeProxy) continue;
            float mult = At<float>(p, 0x38);
            const float* hazeCol = (const float*)((const char*)p + 0x0c);
            if (mult <= 0.001f || (hazeCol[0] + hazeCol[1] + hazeCol[2]) <= 0.001f) continue;

            const float* sunPos  = (const float*)((const char*)p + 0x40);
            const float* viewOrg = (const float*)(view + 0x1d0);
            wx = sunPos[0] - viewOrg[0];
            wy = sunPos[1] - viewOrg[1];
            wz = sunPos[2] - viewOrg[2];
            float lenSq = wx * wx + wy * wy + wz * wz;
            if (lenSq > 1e-4f) {
                float inv = 1.0f / std::sqrt(lenSq);
                wx *= inv; wy *= inv; wz *= inv;
                found = true;
                break;
            }
        }
    }

    // Fallback when user disabled TdSunHaze in INI: inspect FScene::Lights for brightest upward directional sun.
    if (!found && Global<uint32_t>(kAddrTdSunHaze) == 0) {
        const void* scene = At<const void*>(sceneRenderer, 0x00);
        if (scene) {
            const char* lightData = At<const char*>(scene, 0xeb4);
            const uint32_t* allocFlags = (const uint32_t*)((const char*)scene + 0xecc);
            int numBits = (int)allocFlags[1];
            const uint32_t* bits = allocFlags[0] ? (const uint32_t*)allocFlags[0] : (allocFlags + 3);
            if (lightData && bits && numBits > 0 && numBits <= 4096) {
                float bestLuma = 0.05f;
                for (int i = 0; i < numBits; ++i) {
                    if ((bits[i >> 5] & (1u << (i & 31))) == 0) continue;
                    const void* light = *(void* const*)(lightData + i * 0x30);
                    if (!light || *(const uintptr_t*)light != kVtableDirLightInfo) continue;
                    if (At<uint8_t>(light, 0x118) != 2) continue; // LightType_Directional
                    const float* col = (const float*)((const char*)light + 0xd0);
                    float luma = 0.2126f * col[0] + 0.7152f * col[1] + 0.0722f * col[2];
                    if (luma <= bestLuma) continue;
                    const float* dir = (const float*)((const char*)light + 0xc0);
                    float lenSq = dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2];
                    if (lenSq <= 1e-6f) continue;
                    float inv = 1.0f / std::sqrt(lenSq);
                    if (dir[2] * inv <= 0.08f) continue; // sun must be above horizon
                    bestLuma = luma;
                    wx = dir[0] * inv; wy = dir[1] * inv; wz = dir[2] * inv;
                    found = true;
                }
            }
        }
    }

    if (!found) return false;

    // Transform world direction into UE3 view space using upper 3x3 of row-major ViewMatrix (+0x50).
    const float* vm = (const float*)(view + 0x50);
    float vx = wx * vm[0] + wy * vm[4] + wz * vm[8];
    float vy = wx * vm[1] + wy * vm[5] + wz * vm[9];
    float vz = wx * vm[2] + wy * vm[6] + wz * vm[10];
    float vLenSq = vx * vx + vy * vy + vz * vz;
    if (vLenSq <= 1e-6f) return false;
    float invV = 1.0f / std::sqrt(vLenSq);
    outDir[0] = vx * invV;
    outDir[1] = vy * invV;
    outDir[2] = vz * invV;
    return true;
}

bool AnyPreFogWanted() {
    for (int i = 0; i < g_numEffects; ++i)
        if (g_effects[i].wantPreFog && g_effects[i].wantPreFog()) return true;
    return false;
}
bool AnyPostSceneWanted() {
    for (int i = 0; i < g_numEffects; ++i)
        if (g_effects[i].wantPostScene && g_effects[i].wantPostScene()) return true;
    return false;
}

// ---- Hook 1: FSceneRenderer::RenderPostProcessEffects(DPG, 1) at 0x00CE743A ----
using RenderPP_t = uint32_t(__thiscall*)(void*, uint32_t, uint32_t);
uint32_t __fastcall HookPreTransPP(void* sceneRenderer, void*, uint32_t dpg, uint32_t bPreTrans) {
    uint32_t ret = ((RenderPP_t)kTargetPreTransPP)(sceneRenderer, dpg, bPreTrans);
    if (dpg != 1 || bPreTrans == 0 || sceneRenderer == enlargedMirrorRenderer || !AnyPreFogWanted()) return ret;
    static const bool alternate = ub::CfgBool("Harness", "AlternateShading", false); static unsigned frame;
    if (alternate && (++frame & 1)) return ret;         // test runs only: every other picture without it, to see what it draws

    IDirect3DDevice9* dev = GetD3DDevice();
    IDirect3DTexture9* scTex  = RhiToTex(Global<void*>(kAddrSceneColorTex));
    IDirect3DSurface9* scSurf = RhiToSurf(Global<void*>(kAddrSceneColorSurf));
    UINT bufW = Global<UINT>(kAddrBufferSizeX);
    UINT bufH = Global<UINT>(kAddrBufferSizeY);
    if (!dev || !scTex || !scSurf || bufW < 100 || bufH < 100) { ub::EffectNote("effects: no scene picture yet, device %d texture %d surface %d", dev != nullptr, scTex != nullptr, scSurf != nullptr); return ret; }
    ub::EffectNote("effects: scene picture %dx%d, views %d", (int)bufW, (int)bufH, At<int>(sceneRenderer, 0x48));

    const char* viewsData = At<const char*>(sceneRenderer, 0x44);
    int numViews = At<int>(sceneRenderer, 0x48);
    if (!viewsData || numViews <= 0 || numViews > 16) return ret;

    if (g_lockInit) EnterCriticalSection(&g_resLock);
    CheckDeviceChange(dev);

    bool modified = false;
    bool msaa = !ub::fsrActive && Global<uint32_t>(kAddrMaxMultisamples) > 1;
    for (int vi = 0; vi < numViews; ++vi) {
        const char* view = viewsData + vi * kViewStride;
        const float* proj = (const float*)(view + 0x90);
        // Perspective views only (M[3][3] == 0); skip orthographic / 2D UI views and tiny views.
        if (proj[15] >= 0.5f || std::fabs(proj[0]) < 1e-4f || std::fabs(proj[5]) < 1e-4f) continue;

        int rtX = At<int>(view, 0x34);
        int rtY = At<int>(view, 0x38);
        int rtW = At<int>(view, 0x3c);
        int rtH = At<int>(view, 0x40);
        if (rtW < 100 || rtH < 100 || rtX < 0 || rtY < 0 ||
            (UINT)(rtX + rtW) > bufW || (UINT)(rtY + rtH) > bufH) continue;

        ViewContext ctx{};
        ctx.view           = view;
        ctx.dev            = dev;
        ctx.sceneColorTex  = scTex;
        ctx.sceneColorSurf = scSurf;
        ctx.bufW           = bufW;
        ctx.bufH           = bufH;
        ctx.rtX            = rtX;
        ctx.rtY            = rtY;
        ctx.rtW            = rtW;
        ctx.rtH            = rtH;
        ctx.proj00         = proj[0];
        ctx.proj11         = proj[5];
        ctx.proj20         = proj[8];
        ctx.proj21         = proj[9];
        ctx.hasSun         = ExtractSunViewDir(sceneRenderer, view, ctx.sunDirView);
        ctx.depthA         = proj[14];
        ctx.depthB         = proj[10];
        ctx.isMSAA         = msaa;

        if (ub::Shared().onEffect) ub::Shared().onEffect(0, false);
        for (int i = 0; i < g_numEffects; ++i) {
            if (g_effects[i].wantPreFog && g_effects[i].wantPreFog() && g_effects[i].onPreFog) {
                modified |= g_effects[i].onPreFog(ctx);
            }
        }
        if (ub::Shared().onEffect) ub::Shared().onEffect(0, true);
    }

    if (g_lockInit) LeaveCriticalSection(&g_resLock);
    return ret | (modified ? 1u : 0u);
}

// ---- Hook 2: FSceneRenderer::RenderOcclusionQueries() at 0x00CE763F (after RenderFinish, before HUD) ----
using OcclusionFinish_t = void(__thiscall*)(void*);
using GetRTSurf_t = void**(__thiscall*)(void*);

void __fastcall HookPostScene(void* sceneRenderer, void*) {
    if (sceneRenderer != enlargedMirrorRenderer && AnyPostSceneWanted()) {
        uint32_t showFlagsLo = At<uint32_t>(sceneRenderer, 0x18);
        const char* viewsData = At<const char*>(sceneRenderer, 0x44);
        int numViews = At<int>(sceneRenderer, 0x48);
        IDirect3DDevice9* dev = GetD3DDevice();
        ub::EffectNote("effects: finished picture, views %d, show flags %X, device %d", numViews, (int)showFlagsLo, dev != nullptr);

        // Only process real 3D lit scene renders (skip FX_PostProcessUI passes, wireframe, empty views).
        if (dev && (showFlagsLo & kShowLighting) && viewsData && numViews > 0 && numViews <= 16) {
            int bResolveScene = At<int>(sceneRenderer, 0x3c); // ViewFamily.bResolveScene (+4 + 0x38)
            IDirect3DSurface9* targetSurf = nullptr;
            bool releaseTarget = false;

            if (bResolveScene != 0) {
                void* renderTarget = At<void*>(sceneRenderer, 0x10);
                if (renderTarget) {
                    void** surfRef = ((GetRTSurf_t)VT(renderTarget, 0x04))(renderTarget);
                    void* rhiSurf = surfRef ? *surfRef : nullptr;
                    if (rhiSurf) {
                        targetSurf = RhiToSurf(rhiSurf);
                    } else {
                        void* rhi = Global<void*>(kAddrGRHI);
                        void* bbWrap = rhi ? At<void*>(rhi, 0x14) : nullptr;
                        targetSurf = bbWrap ? At<IDirect3DSurface9*>(bbWrap, 0x08) : nullptr;
                    }
                }
            } else {
                // Menu / UI overlay follows (FX_PostProcessUI will composite on top of DefaultColorUI texture).
                IDirect3DTexture9* uiTex = RhiToTex(Global<void*>(kAddrDefaultColorUITex));
                if (uiTex && SUCCEEDED(uiTex->GetSurfaceLevel(0, &targetSurf))) {
                    releaseTarget = true;
                }
            }

            if (!targetSurf) ub::EffectNote("effects: finished picture has no target, resolve %d", bResolveScene);
            if (targetSurf) {
                D3DSURFACE_DESC desc{};
                if (SUCCEEDED(targetSurf->GetDesc(&desc)) && desc.Width >= 100 && desc.Height >= 100) {
                    if (g_lockInit) EnterCriticalSection(&g_resLock);
                    CheckDeviceChange(dev);
                    ub::EffectNote("effects: finished picture %dx%d, resolve %d", (int)desc.Width, (int)desc.Height, bResolveScene);

                    for (int vi = 0; vi < numViews; ++vi) {
                        const char* view = viewsData + vi * kViewStride;
                        const float* proj = (const float*)(view + 0x90);
                        if (proj[15] >= 0.5f) continue; // skip orthographic/UI views

                        int vx, vy, vw, vh;
                        if (bResolveScene != 0) {
                            vx = (int)std::lround(At<float>(view, 0x24));
                            vy = (int)std::lround(At<float>(view, 0x28));
                            vw = (int)std::lround(At<float>(view, 0x2c));
                            vh = (int)std::lround(At<float>(view, 0x30));
                        } else {
                            vx = At<int>(view, 0x34);
                            vy = At<int>(view, 0x38);
                            vw = At<int>(view, 0x3c);
                            vh = At<int>(view, 0x40);
                        }
                        if (vx < 0) { vw += vx; vx = 0; }
                        if (vy < 0) { vh += vy; vy = 0; }
                        if (vx + vw > (int)desc.Width)  vw = (int)desc.Width  - vx;
                        if (vy + vh > (int)desc.Height) vh = (int)desc.Height - vy;
                        if (vw < 100 || vh < 100) continue;

                        PostSceneContext pctx{};
                        pctx.dev        = dev;
                        pctx.targetSurf = targetSurf;
                        pctx.targetFmt  = desc.Format;
                        pctx.targetW    = desc.Width;
                        pctx.targetH    = desc.Height;
                        pctx.x          = vx;
                        pctx.y          = vy;
                        pctx.w          = vw;
                        pctx.h          = vh;
                        pctx.isMSAA     = (desc.MultiSampleType != D3DMULTISAMPLE_NONE);

                        if (ub::Shared().onEffect) ub::Shared().onEffect(1, false);
                        for (int i = 0; i < g_numEffects; ++i) {
                            if (g_effects[i].wantPostScene && g_effects[i].wantPostScene() && g_effects[i].onPostScene) {
                                g_effects[i].onPostScene(pctx);
                            }
                        }
                        if (ub::Shared().onEffect) ub::Shared().onEffect(1, true);
                    }

                    if (g_lockInit) LeaveCriticalSection(&g_resLock);
                }
                if (releaseTarget) targetSurf->Release();
            }
        }
    }
    ((OcclusionFinish_t)kTargetOcclusionFinish)(sceneRenderer);
}

// ---- Hook 3: FSceneRenderTargets::ReleaseDynamicRHI (0x00CEA330) ----
using ReleaseRHI_t = void(__thiscall*)(void*);
ReleaseRHI_t oReleaseDynamicRHI = nullptr;
void __fastcall HookReleaseDynamicRHI(void* self, void*) {
    ReleaseAllEffects();
    oReleaseDynamicRHI(self);
}

// ---- Hook 4: FSceneRenderer::RenderBasePass (0x00CE58F0), its calls for the world at 0x00CE6F91 and 0x00CE70C0 ----
constexpr int kMaxBasePass = 4;
BasePassHooks g_basePass[kMaxBasePass];
int g_numBasePass = 0;
unsigned __fastcall HookBasePass(void* sceneRenderer, void*, unsigned dpg, unsigned opaque) {
    if (dpg == 1) for (int i = 0; i < g_numBasePass; ++i) if (g_basePass[i].before) g_basePass[i].before(sceneRenderer, opaque);
    const unsigned result = ((unsigned(__thiscall*)(void*, unsigned, unsigned))0x00CE58F0)(sceneRenderer, dpg, opaque);
    if (dpg == 1) for (int i = 0; i < g_numBasePass; ++i) if (g_basePass[i].after) g_basePass[i].after(sceneRenderer, opaque);
    return result;
}

bool Early() {
    Shared().newDevice = MakeDepthReadable;
    InitializeCriticalSection(&g_resLock);
    g_lockInit = true;
    bool ok = true;
    ok &= ub::PatchCall(kCallPreTransPP, kTargetPreTransPP, (void*)HookPreTransPP, "GraphicsEffects pre-fog hook");
    ok &= ub::PatchCall(kCallOcclusionFinish, kTargetOcclusionFinish, (void*)HookPostScene, "GraphicsEffects post-scene hook");
    ok &= ub::HookFn(kFnReleaseDynamicRHI, (void*)HookReleaseDynamicRHI, (void**)&oReleaseDynamicRHI,
                     "\x6A\xFF\x68\xE0\xC2\x98\x01", 7, "FSceneRenderTargets::ReleaseDynamicRHI");
    return ok;
}

} // namespace

// ---- Public helpers ----
void MakeDepthReadable(IDirect3DDevice9* dev) {
    if (CfgBool("Graphics", "ReadableDepth", true)) createDepth.Install(dev, HookCreateDepth, "IDirect3DDevice9::CreateDepthStencilSurface");
}

void EffectNote(const char* text, int a, int b, int c) {
    static const char* seen[48]; static int n;
    for (int i = 0; i < n; ++i) if (seen[i] == text) return;
    if (n == 48) return;
    seen[n++] = text; ub::Log(text, a, b, c);
}

IDirect3DTexture9* CopySceneDepth(IDirect3DDevice9* dev, UINT w, UINT h) {
    if (!EnsureShared(dev)) return nullptr;                 // first, because for a new device it releases everything shared, this texture included
    constexpr D3DFORMAT INTZ = kReadableDepth, RESZ = (D3DFORMAT)MAKEFOURCC('R','E','S','Z');
    constexpr DWORD kCopy = 0x7FA05000;
    IDirect3DSurface9* ds = nullptr; D3DSURFACE_DESC d{}; dev->GetDepthStencilSurface(&ds);
    if (!ds) { EffectNote("effects: no depth surface bound"); return nullptr; }
    ds->GetDesc(&d); IDirect3DTexture9* own = nullptr; if (d.Format == INTZ) ds->GetContainer(__uuidof(IDirect3DTexture9), (void**)&own);
    ds->Release();
    if (d.Width != w || d.Height != h) { if (own) own->Release(); EffectNote("effects: depth surface is %dx%d", (int)d.Width, (int)d.Height); return nullptr; }
    if (own) { own->Release(); EffectNote("effects: the scene's own depth is readable, no copy"); return own; }       // stays alive as long as its surface is bound
    if (g_depthDev != dev || g_depthW != w || g_depthH != h) {
        if (g_depthTex) { g_depthTex->Release(); g_depthTex = nullptr; }
        g_depthDev = dev; g_depthW = w; g_depthH = h;                                   // tried once per device and size
        IDirect3D9* d3d = nullptr; D3DDEVICE_CREATION_PARAMETERS cp{}; D3DDISPLAYMODE dm{}; HRESULT hr = E_FAIL;
        if (SUCCEEDED(dev->GetDirect3D(&d3d)) && SUCCEEDED(dev->GetCreationParameters(&cp)) && SUCCEEDED(d3d->GetAdapterDisplayMode(cp.AdapterOrdinal, &dm))
            && SUCCEEDED(hr = d3d->CheckDeviceFormat(cp.AdapterOrdinal, cp.DeviceType, dm.Format, D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE, RESZ)))
            hr = dev->CreateTexture(w, h, 1, D3DUSAGE_DEPTHSTENCIL, INTZ, D3DPOOL_DEFAULT, &g_depthTex, nullptr);
        if (d3d) d3d->Release();
        EffectNote(g_depthTex ? "effects: exact depth %dx%d" : "effects: this graphics card offers no exact depth (%dx%d, %X), ambient shading stays off", (int)w, (int)h, (int)hr);
    }
    if (!g_depthTex) return nullptr;
    // The copy hangs on a render state; the AMD driver wants a draw with the texture bound first, so draw one point that writes nothing.
    IDirect3DBaseTexture9* tex = nullptr; IDirect3DVertexShader9* vs = nullptr; IDirect3DPixelShader9* ps = nullptr; IDirect3DVertexDeclaration9* decl = nullptr;
    IDirect3DVertexBuffer9* vb = nullptr; UINT off = 0, stride = 0; DWORD z, zw, color, point, stencil; const float none[3] = {};
    dev->GetTexture(0, &tex); dev->GetVertexShader(&vs); dev->GetPixelShader(&ps); dev->GetVertexDeclaration(&decl); dev->GetStreamSource(0, &vb, &off, &stride);
    dev->GetRenderState(D3DRS_ZENABLE, &z); dev->GetRenderState(D3DRS_ZWRITEENABLE, &zw); dev->GetRenderState(D3DRS_COLORWRITEENABLE, &color);
    dev->GetRenderState(D3DRS_POINTSIZE, &point); dev->GetRenderState(D3DRS_STENCILENABLE, &stencil);
    dev->SetVertexShader(nullptr); dev->SetPixelShader(nullptr); dev->SetFVF(D3DFVF_XYZ); dev->SetTexture(0, g_depthTex);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE); dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE); dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0); dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->DrawPrimitiveUP(D3DPT_POINTLIST, 1, none, sizeof none);
    dev->SetRenderState(D3DRS_ZENABLE, TRUE); dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE); dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetRenderState(D3DRS_POINTSIZE, kCopy); dev->SetRenderState(D3DRS_POINTSIZE, 0);
    dev->SetRenderState(D3DRS_POINTSIZE, point == kCopy ? 0 : point); dev->SetRenderState(D3DRS_ZENABLE, z); dev->SetRenderState(D3DRS_ZWRITEENABLE, zw);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, color); dev->SetRenderState(D3DRS_STENCILENABLE, stencil);
    dev->SetTexture(0, tex); dev->SetVertexShader(vs); dev->SetPixelShader(ps); dev->SetVertexDeclaration(decl); dev->SetStreamSource(0, vb, off, stride);
    if (tex) tex->Release(); if (vs) vs->Release(); if (ps) ps->Release(); if (decl) decl->Release(); if (vb) vb->Release();
    return g_depthTex;
}

bool RenderTarget::Ensure(IDirect3DDevice9* dev, UINT width, UINT height, D3DFORMAT format) {
    if (!dev || width == 0 || height == 0) return false;
    if (owner == dev && tex && surf && w == width && h == height && fmt == format) return true;
    Release();
    if (FAILED(dev->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, format, D3DPOOL_DEFAULT, &tex, nullptr))) {
        Release();
        return false;
    }
    if (FAILED(tex->GetSurfaceLevel(0, &surf))) {
        Release();
        return false;
    }
    owner = dev; w = width; h = height; fmt = format;
    return true;
}

void RenderTarget::Release() {
    if (surf) { surf->Release(); surf = nullptr; }
    if (tex)  { tex->Release();  tex  = nullptr; }
    owner = nullptr; w = 0; h = 0; fmt = D3DFMT_UNKNOWN;
}

void DeviceStateGuard::Begin(IDirect3DDevice9* device, int samplers, int vsConstRegs, int psConstRegs) {
    dev = device;
    numSamplers = std::min(std::max(samplers, 0), kMaxSamplers);
    numVsConst  = std::min(std::max(vsConstRegs, 0), kMaxVsConst);
    numPsConst  = std::min(std::max(psConstRegs, 0), kMaxPsConst);

    dev->GetRenderTarget(0, &rt0);
    dev->GetDepthStencilSurface(&ds);
    dev->GetViewport(&vp);
    dev->GetVertexShader(&vs);
    dev->GetPixelShader(&ps);
    dev->GetVertexDeclaration(&vdecl);
    dev->GetStreamSource(0, &vb, &vbOff, &vbStride);

    if (numVsConst > 0) dev->GetVertexShaderConstantF(0, vsConst, (UINT)numVsConst);
    if (numPsConst > 0) dev->GetPixelShaderConstantF(0, psConst, (UINT)numPsConst);

    dev->GetRenderState(D3DRS_ZENABLE,                 &rsZEnable);
    dev->GetRenderState(D3DRS_ZWRITEENABLE,            &rsZWrite);
    dev->GetRenderState(D3DRS_ZFUNC,                   &rsZFunc);
    dev->GetRenderState(D3DRS_STENCILENABLE,           &rsStencil);
    dev->GetRenderState(D3DRS_CULLMODE,                &rsCull);
    dev->GetRenderState(D3DRS_ALPHABLENDENABLE,        &rsAlphaBlend);
    dev->GetRenderState(D3DRS_SRCBLEND,                &rsSrcBlend);
    dev->GetRenderState(D3DRS_DESTBLEND,               &rsDstBlend);
    dev->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,&rsSepAlpha);
    dev->GetRenderState(D3DRS_ALPHATESTENABLE,         &rsAlphaTest);
    dev->GetRenderState(D3DRS_COLORWRITEENABLE,        &rsColorWrite);
    dev->GetRenderState(D3DRS_SCISSORTESTENABLE,       &rsScissor);
    dev->GetRenderState(D3DRS_SRGBWRITEENABLE,         &rsSrgbWrite);

    for (int i = 0; i < numSamplers; ++i) {
        dev->GetTexture((DWORD)i, &sampTex[i]);
        dev->GetSamplerState((DWORD)i, D3DSAMP_MINFILTER,   &sampMin[i]);
        dev->GetSamplerState((DWORD)i, D3DSAMP_MAGFILTER,   &sampMag[i]);
        dev->GetSamplerState((DWORD)i, D3DSAMP_MIPFILTER,   &sampMip[i]);
        dev->GetSamplerState((DWORD)i, D3DSAMP_ADDRESSU,    &sampAddrU[i]);
        dev->GetSamplerState((DWORD)i, D3DSAMP_ADDRESSV,    &sampAddrV[i]);
        dev->GetSamplerState((DWORD)i, D3DSAMP_SRGBTEXTURE, &sampSrgb[i]);
    }

    // Set clean full-screen post-process baseline state.
    dev->SetDepthStencilSurface(nullptr);
    dev->SetRenderState(D3DRS_ZENABLE,                 FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE,            FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE,           FALSE);
    dev->SetRenderState(D3DRS_CULLMODE,                D3DCULL_NONE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE,        FALSE);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE,         FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE,        0x0Fu);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE,       FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE,         FALSE);
}

DeviceStateGuard::~DeviceStateGuard() {
    if (!dev) return;

    for (int i = 0; i < numSamplers; ++i) {
        dev->SetTexture((DWORD)i, sampTex[i]);
        if (sampTex[i]) sampTex[i]->Release();
        dev->SetSamplerState((DWORD)i, D3DSAMP_MINFILTER,   sampMin[i]);
        dev->SetSamplerState((DWORD)i, D3DSAMP_MAGFILTER,   sampMag[i]);
        dev->SetSamplerState((DWORD)i, D3DSAMP_MIPFILTER,   sampMip[i]);
        dev->SetSamplerState((DWORD)i, D3DSAMP_ADDRESSU,    sampAddrU[i]);
        dev->SetSamplerState((DWORD)i, D3DSAMP_ADDRESSV,    sampAddrV[i]);
        dev->SetSamplerState((DWORD)i, D3DSAMP_SRGBTEXTURE, sampSrgb[i]);
    }

    dev->SetRenderTarget(0, rt0);
    if (rt0) rt0->Release();
    dev->SetDepthStencilSurface(ds);
    if (ds) ds->Release();
    dev->SetViewport(&vp);

    dev->SetVertexShader(vs);
    if (vs) vs->Release();
    dev->SetPixelShader(ps);
    if (ps) ps->Release();
    dev->SetVertexDeclaration(vdecl);
    if (vdecl) vdecl->Release();
    dev->SetStreamSource(0, vb, vbOff, vbStride);
    if (vb) vb->Release();

    if (numVsConst > 0) dev->SetVertexShaderConstantF(0, vsConst, (UINT)numVsConst);
    if (numPsConst > 0) dev->SetPixelShaderConstantF(0, psConst, (UINT)numPsConst);

    dev->SetRenderState(D3DRS_ZENABLE,                 rsZEnable);
    dev->SetRenderState(D3DRS_ZWRITEENABLE,            rsZWrite);
    dev->SetRenderState(D3DRS_ZFUNC,                   rsZFunc);
    dev->SetRenderState(D3DRS_STENCILENABLE,           rsStencil);
    dev->SetRenderState(D3DRS_CULLMODE,                rsCull);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE,        rsAlphaBlend);
    dev->SetRenderState(D3DRS_SRCBLEND,                rsSrcBlend);
    dev->SetRenderState(D3DRS_DESTBLEND,               rsDstBlend);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,rsSepAlpha);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE,         rsAlphaTest);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE,        rsColorWrite);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE,       rsScissor);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE,         rsSrgbWrite);
}

bool RegisterBasePass(const BasePassHooks& h) {
    static const bool taken = PatchCall(0x00CE6F91, 0x00CE58F0, (void*)HookBasePass, "world base pass") &&
                              PatchCall(0x00CE70C0, 0x00CE58F0, (void*)HookBasePass, "world base pass, split");
    if (!taken || g_numBasePass == kMaxBasePass) return false;
    g_basePass[g_numBasePass++] = h;
    return true;
}

void RegisterEffect(const EffectHooks& h) {
    if (g_numEffects < kMaxEffects) g_effects[g_numEffects++] = h;
}

void SetSampler(IDirect3DDevice9* dev, DWORD slot, IDirect3DBaseTexture9* tex, bool linear) {
    DWORD f = linear ? D3DTEXF_LINEAR : D3DTEXF_POINT;
    dev->SetTexture(slot, tex);
    dev->SetSamplerState(slot, D3DSAMP_MINFILTER,   f);
    dev->SetSamplerState(slot, D3DSAMP_MAGFILTER,   f);
    dev->SetSamplerState(slot, D3DSAMP_MIPFILTER,   D3DTEXF_NONE);
    dev->SetSamplerState(slot, D3DSAMP_ADDRESSU,    D3DTADDRESS_CLAMP);
    dev->SetSamplerState(slot, D3DSAMP_ADDRESSV,    D3DTADDRESS_CLAMP);
    dev->SetSamplerState(slot, D3DSAMP_SRGBTEXTURE, FALSE);
}

bool DrawFullscreen(IDirect3DDevice9* dev, UINT dstW, UINT dstH,
                    float uvX, float uvY, float uvW, float uvH, IDirect3DPixelShader9* ps,
                    float zDepth) {
    if (!dev || !ps || dstW == 0 || dstH == 0 || !EnsureShared(dev)) return false;

    float vsC[8] = {
        1.0f / (float)dstW, 1.0f / (float)dstH, zDepth, 0.0f,
        uvX, uvY, uvW, uvH
    };
    dev->SetVertexShaderConstantF(0, vsC, 2);
    dev->SetVertexShader(g_fsVS);
    dev->SetPixelShader(ps);
    dev->SetVertexDeclaration(g_fsVDecl);
    dev->SetStreamSource(0, g_fsVB, 0, sizeof(FullscreenVertex));
    return SUCCEEDED(dev->DrawPrimitive(D3DPT_TRIANGLELIST, 0, 1));
}

bool EnsurePixelShader(IDirect3DDevice9* dev, IDirect3DDevice9*& owner,
                       IDirect3DPixelShader9*& ps, const DWORD* bytecode) {
    if (!dev || !bytecode) return false;
    if (owner == dev && ps) return true;
    if (ps) { ps->Release(); ps = nullptr; }
    owner = nullptr;
    if (FAILED(dev->CreatePixelShader(bytecode, &ps))) return false;
    owner = dev;
    return true;
}

} // namespace ub

UB_MODULE(effects, "GraphicsEffects", ub::Early, nullptr, nullptr, nullptr);
