// Shared Direct3D 9 post-process infrastructure for render-thread graphics effects.
// Manages full-screen triangle rendering, reusable render targets, manual minimal device state
// save/restore, device reset / resolution-change cleanup, and FSceneRenderer::Render hooks.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d9.h>
#include <atomic>
#include <cstdint>

namespace ub {

// Render thread only, scoped to the nested draw of an enlarged planar mirror.
// Its oblique projection invalidates the ordinary two-coefficient AO depth
// formula. Smooth edges once on the final picture, after sampling the mirror.
inline const void* enlargedMirrorRenderer = nullptr;
// The glass material can drop its null fallback when this provider is built.
#define UB_LIVE_MIRRORS 1
inline const void* extraMirrorTarget = nullptr;
inline UINT extraMirrorWidth = 0, extraMirrorHeight = 0;
inline const void* facadeTarget = nullptr;
int MirrorDetail();
float MirrorWeight(int id);
// True from the base pass to the end of the lights of the main view while the glass of all buildings shows the city (city_mirrors.cpp): the
// still picture and the live mirror of glass_reflections.cpp leave their facade alone then.
inline bool cityShown = false;
// Stays set between pictures, so the game thread can stop requesting the live mirror.
inline std::atomic<bool> cityReady{false};
// Called by glass_reflections.cpp in front of the pictures a view asks for (entry of CE4850): the camera is known, nothing of the picture is drawn yet.
// Its only caller CE811B belongs to smooth_arms.cpp, which also compares the bytes around it, so nobody else may patch there. Set it in Module::early.
inline void (*beforeCaptures)(void* renderer) = nullptr;

// Reusable D3D9 render target texture + level-0 surface (zero allocation once sized).
struct RenderTarget {
    IDirect3DTexture9* tex = nullptr;
    IDirect3DSurface9* surf = nullptr;
    UINT w = 0, h = 0;
    D3DFORMAT fmt = D3DFMT_UNKNOWN;
    IDirect3DDevice9* owner = nullptr;

    bool Ensure(IDirect3DDevice9* dev, UINT width, UINT height, D3DFORMAT format);
    void Release();
};

// Saves and restores only the exact D3D9 device states modified by full-screen post-process passes.
// Avoids IDirect3DStateBlock9 (too slow at 650+ FPS).
struct DeviceStateGuard {
    static constexpr int kMaxSamplers = 3;
    static constexpr int kMaxVsConst  = 4;
    static constexpr int kMaxPsConst  = 8;

    IDirect3DDevice9* dev = nullptr;
    int numSamplers = 0, numVsConst = 0, numPsConst = 0;

    IDirect3DSurface9* rt0 = nullptr;
    IDirect3DSurface9* ds  = nullptr;
    D3DVIEWPORT9 vp{};
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DPixelShader9*  ps = nullptr;
    IDirect3DVertexDeclaration9* vdecl = nullptr;
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT vbOff = 0, vbStride = 0;

    float vsConst[kMaxVsConst * 4]{};
    float psConst[kMaxPsConst * 4]{};

    DWORD rsZEnable = 0, rsZWrite = 0, rsZFunc = 0, rsStencil = 0, rsCull = 0;
    DWORD rsAlphaBlend = 0, rsSrcBlend = 0, rsDstBlend = 0, rsSepAlpha = 0;
    DWORD rsAlphaTest = 0, rsColorWrite = 0, rsScissor = 0, rsSrgbWrite = 0;

    IDirect3DBaseTexture9* sampTex[kMaxSamplers]{};
    DWORD sampMin[kMaxSamplers]{}, sampMag[kMaxSamplers]{}, sampMip[kMaxSamplers]{};
    DWORD sampAddrU[kMaxSamplers]{}, sampAddrV[kMaxSamplers]{}, sampSrgb[kMaxSamplers]{};

    void Begin(IDirect3DDevice9* device, int samplers, int vsConstRegs, int psConstRegs);
    ~DeviceStateGuard();
};

// View data passed to pre-fog SDPG_World effects (runs after base pass + lights + modulated shadows,
// before fog, translucency and SDPG_Foreground first-person body).
struct ViewContext {
    IDirect3DDevice9*  dev = nullptr;
    IDirect3DTexture9* sceneColorTex  = nullptr; // resolved FP16 SceneColor (RGB = base light, A = linear depth w)
    IDirect3DSurface9* sceneColorSurf = nullptr; // live DefaultColor surface (MSAA when MaxMultisamples > 1)
    UINT bufW = 0, bufH = 0;                     // GSceneRenderTargets.BufferSizeX/Y
    int  rtX = 0, rtY = 0, rtW = 0, rtH = 0;     // active view rect inside SceneColor
    float proj00 = 1.0f, proj11 = 1.0f;          // ProjectionMatrix[0][0], [1][1]
    float proj20 = 0.0f, proj21 = 0.0f;          // ProjectionMatrix[2][0], [2][1]
    float sunDirView[3] = { 0.0f, 1.0f, 0.0f };  // unit vector toward sun in UE3 view space (+X right, +Y up, +Z fwd)
    float depthA = 0, depthB = 0;                // distance = depthA / (depth - depthB) for CopySceneDepth()
    bool hasSun = false;                         // true when an outdoor sunlit haze/directional sun is active
    bool isMSAA = false;
    const void* view = nullptr;                   // borrowed FViewInfo, only during this pass
};

// Lets the game create the scene's depth in a format that shaders can read. Call it for a new device, before the game creates its surfaces.
void MakeDepthReadable(IDirect3DDevice9* dev);

// The exact depth of the scene as a texture: the bound depth itself where it is readable, else copied from it (AMD's RESZ, also in DXVK). Null where
// neither is offered.
// The game's own copy in SceneColor.a has 16 bits: 2 units per step beyond 2048 units, which makes flat walls look bumpy.
IDirect3DTexture9* CopySceneDepth(IDirect3DDevice9* dev, UINT width, UINT height);

// Writes each distinct (literal) text to the log once: an effect that silently does nothing must be visible there.
void EffectNote(const char* text, int a = 0, int b = 0, int c = 0);

// Target data passed to post-scene effects (runs after tone mapping & motion blur, before HUD & UI).
struct PostSceneContext {
    IDirect3DDevice9*  dev = nullptr;
    IDirect3DSurface9* targetSurf = nullptr;     // Viewport BackBuffer (or DefaultColorUI when UI overlay follows)
    D3DFORMAT targetFmt = D3DFMT_UNKNOWN;
    UINT targetW = 0, targetH = 0;
    int  x = 0, y = 0, w = 0, h = 0;             // active view rect inside targetSurf
    bool isMSAA = false;
};

struct EffectHooks {
    bool (*wantPreFog)() = nullptr;
    bool (*onPreFog)(const ViewContext& v) = nullptr;
    bool (*wantPostScene)() = nullptr;
    void (*onPostScene)(const PostSceneContext& p) = nullptr;
    void (*onReset)() = nullptr;
};

void RegisterEffect(const EffectHooks& h);

// Around the base pass of the world (group 1) of every renderer, mirrors' nested ones too. The game calls it for the opaque part and, when it draws
// the scene split, a second time for the rest (opaque 0). The two calls belong to effects.cpp; everybody who needs them registers here, in
// Module::early. Render thread, in the order of registration. False: the game's bytes are not the expected ones.
struct BasePassHooks {
    void (*before)(void* renderer, unsigned opaque) = nullptr;
    void (*after)(void* renderer, unsigned opaque) = nullptr;
};
bool RegisterBasePass(const BasePassHooks& h);

// Bind a texture with clamp addressing, point or linear filtering, and linear sampling (no sRGB).
void SetSampler(IDirect3DDevice9* dev, DWORD slot, IDirect3DBaseTexture9* tex, bool linear);

// Draw a D3D9 half-pixel-exact full-screen triangle over the active viewport of size (dstW, dstH),
// mapping [0..1]^2 to [uvX..uvX+uvW] x [uvY..uvY+uvH] at clip Z = zDepth (0.0f default).
bool DrawFullscreen(IDirect3DDevice9* dev, UINT dstW, UINT dstH,
                    float uvX, float uvY, float uvW, float uvH, IDirect3DPixelShader9* ps,
                    float zDepth = 0.0f);

// Helper to create a pixel shader once and cache it per device.
bool EnsurePixelShader(IDirect3DDevice9* dev, IDirect3DDevice9*& owner,
                       IDirect3DPixelShader9*& ps, const DWORD* bytecode);

} // namespace ub
