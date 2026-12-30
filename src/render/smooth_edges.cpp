// SMAA 1x morphological edge smoothing (Pixel Shader 3.0).
// Runs on the tone-mapped picture after motion blur and strictly before HUD, subtitles and menus.
// Keeps flat texture areas bit-identical (zero blurriness added, zero sharpening needed) and
// preserves 1 px thin wires and text-like textures via local contrast adaptation and crossing-pattern rules.
// MSAA remains independently available via the game's MaxMultisamples setting.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ub {

// ---- Settings (read at startup from [Graphics] in unbound.ini; EdgeSmoothing switches live in the menu) ----
bool  g_smaaEnabled   = true;
float g_smaaStrength  = 1.0f;   // 0..1 blend weight multiplier
float g_smaaThreshold = 0.08f;  // luma edge threshold (0.08 = SMAA High-like sensitivity)

// ---- Pure C++ mirror of the 3-pass SMAA 1x shader math (for offline synthetic-image tests) ----
namespace smaa_math {

struct Rgb  { float r, g, b; };
struct Edge { float l, t; };
struct Wt   { float top, bot, left, right; };

inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float Saturate(float v) { return Clamp(v, 0.0f, 1.0f); }
inline float Luma(Rgb c) { return c.r * 0.2126f + c.g * 0.7152f + c.b * 0.0722f; }

inline Rgb SampleColor(const Rgb* img, int w, int h, int x, int y) {
    x = std::max(0, std::min(w - 1, x));
    y = std::max(0, std::min(h - 1, y));
    return img[y * w + x];
}
inline Edge SampleEdge(const Edge* img, int w, int h, int x, int y) {
    x = std::max(0, std::min(w - 1, x));
    y = std::max(0, std::min(h - 1, y));
    return img[y * w + x];
}
inline Wt SampleWt(const Wt* img, int w, int h, int x, int y) {
    x = std::max(0, std::min(w - 1, x));
    y = std::max(0, std::min(h - 1, y));
    return img[y * w + x];
}

// Pass 1 mirror (smaa_edge.hlsl)
inline void EdgePass(const Rgb* src, Edge* dst, int w, int h, float thresh = 0.08f, float lca = 2.0f) {
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float lC = Luma(SampleColor(src, w, h, x, y));
            float lL = Luma(SampleColor(src, w, h, x - 1, y));
            float lT = Luma(SampleColor(src, w, h, x, y - 1));
            float dL = std::fabs(lC - lL);
            float dT = std::fabs(lC - lT);
            float eL = (dL >= thresh) ? 1.0f : 0.0f;
            float eT = (dT >= thresh) ? 1.0f : 0.0f;
            if (eL + eT == 0.0f) {
                dst[y * w + x] = { 0.0f, 0.0f };
                continue;
            }
            float lR  = Luma(SampleColor(src, w, h, x + 1, y));
            float lB  = Luma(SampleColor(src, w, h, x, y + 1));
            float lL2 = Luma(SampleColor(src, w, h, x - 2, y));
            float lT2 = Luma(SampleColor(src, w, h, x, y - 2));
            float dR  = std::fabs(lC - lR);
            float dB  = std::fabs(lC - lB);
            float dL2 = std::fabs(lL - lL2);
            float dT2 = std::fabs(lT - lT2);

            float maxDelta  = std::max(std::max(dL, dT), std::max(dR, dB));
            float maxLocalL = std::max(maxDelta, dL2);
            float maxLocalT = std::max(maxDelta, dT2);
            if (lca * dL < maxLocalL) eL = 0.0f;
            if (lca * dT < maxLocalT) eT = 0.0f;
            dst[y * w + x] = { eL, eT };
        }
    }
}

// Exact analytical trapezoid area mirror (smaa_weights.hlsl)
inline void AnalyticArea(float d1, float d2, float e1, float e2, float cornerPreserve, float& wx, float& wy) {
    wx = 0.0f; wy = 0.0f;
    float d = d1 + d2 + 1.0f;
    if ((e1 < 0.5f && e2 < 0.5f) || (e1 > 2.5f && e2 > 2.5f)) return;
    bool sameSide = (std::fabs(e1 - e2) < 0.5f) && (e1 > 0.5f && e1 < 2.5f);
    if (sameSide && d <= 3.5f) return;

    float halfD = 0.5f * d;
    if (e1 > 0.5f && e1 < 2.5f && d1 < halfD) {
        float h0 = 0.5f * (1.0f - d1 / halfD);
        float h1 = 0.5f * (1.0f - std::min(d1 + 1.0f, halfD) / halfD);
        float fracCov = std::min(halfD - d1, 1.0f);
        float area = 0.5f * (h0 + h1) * fracCov;
        if (d1 < 0.5f && e2 < 0.5f) area *= (1.0f - cornerPreserve);
        if (e1 < 1.5f) wy += area; else wx += area;
    }
    if (e2 > 0.5f && e2 < 2.5f && d2 < halfD) {
        float h0 = 0.5f * (1.0f - d2 / halfD);
        float h1 = 0.5f * (1.0f - std::min(d2 + 1.0f, halfD) / halfD);
        float fracCov = std::min(halfD - d2, 1.0f);
        float area = 0.5f * (h0 + h1) * fracCov;
        if (d2 < 0.5f && e1 < 0.5f) area *= (1.0f - cornerPreserve);
        if (e2 < 1.5f) wy += area; else wx += area;
    }
    wx = Saturate(wx);
    wy = Saturate(wy);
}

// Pass 2 mirror (smaa_weights.hlsl)
// `main(k, r)` = edge between side A (r = -1) and side B (r = 0) at k pixels along it; `cross(k, r)` = edge across it before pixel k in row r.
template <class M, class C> inline void SpanWeights(M main, C cross, float cornerPreserve, float& wx, float& wy) {
    constexpr int kMaxSearch = 32;                  // edges close to straight have long steps
    bool thinA = main(0, -1), thinB = main(0, 1);   // the thing above or below the edge is one pixel thick
    auto end = [&](int k) {
        bool a = cross(k, -1), b = cross(k, 0), a2 = cross(k, -2), b2 = cross(k, 1);
        if (thinA && !thinB) return a && b && !a2 && !b2 ? 2.0f : a && a2 && !b && !cross(k, -3) ? 1.0f : 0.0f;   // a thin line steps down or up,
        if (thinB && !thinA) return a && b && !a2 && !b2 ? 1.0f : b && b2 && !a && !cross(k, 2) ? 2.0f : 0.0f;    // anything else is its end
        if (a && b) return 3.0f;
        return b ? (b2 ? 0.0f : 2.0f) : a ? (a2 ? 0.0f : 1.0f) : 0.0f;      // a crossing longer than one pixel is a real corner, not a step
    };
    auto stop = [&](int k) { return cross(k, -1) || cross(k, 0); };
    int d1 = 0, d2 = 0;
    while (d1 < kMaxSearch && !stop(-d1) && main(-d1 - 1, 0)) ++d1;
    while (d2 < kMaxSearch && !stop(d2 + 1) && main(d2 + 1, 0)) ++d2;
    wx = wy = 0.0f;
    if ((thinA || thinB) && d1 + d2 + 1 <= 3) return;         // text and wires near 45 degrees stay crisp
    AnalyticArea((float)d1, (float)d2, end(-d1), end(d2 + 1), cornerPreserve, wx, wy);
}
inline void WeightsPass(const Edge* edges, Wt* dst, int w, int h, float cornerPreserve = 0.25f, float strength = 1.0f) {
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        Edge e = edges[y * w + x];
        Wt out{ 0, 0, 0, 0 };
        auto L = [&](int i, int j) { return SampleEdge(edges, w, h, x + i, y + j).l > 0.5f; };
        auto T = [&](int i, int j) { return SampleEdge(edges, w, h, x + i, y + j).t > 0.5f; };
        if (e.t > 0.5f) SpanWeights([&](int k, int r) { return T(k, r); }, [&](int k, int r) { return L(k, r); }, cornerPreserve, out.top, out.bot);
        if (e.l > 0.5f) SpanWeights([&](int k, int r) { return L(r, k); }, [&](int k, int r) { return T(r, k); }, cornerPreserve, out.left, out.right);
        dst[y * w + x] = { out.top * strength, out.bot * strength, out.left * strength, out.right * strength };
    }
}

// Pass 3 mirror (smaa_blend.hlsl)
inline void BlendPass(const Rgb* src, const Wt* wts, Rgb* dst, int w, int h) {
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            Wt wC = wts[y * w + x];
            float wR = SampleWt(wts, w, h, x + 1, y).right;
            float wB = SampleWt(wts, w, h, x, y + 1).bot;
            float aR = wR, aB = wB, aL = wC.left, aT = wC.top;
            float maxW = std::max(std::max(aR, aB), std::max(aL, aT));
            Rgb orig = src[y * w + x];
            if (maxW < 1e-4f) {
                dst[y * w + x] = orig;
                continue;
            }
            bool horiz = std::max(aR, aL) > std::max(aB, aT);
            float bp = horiz ? aR : aB;
            float bn = horiz ? aL : aT;
            Rgb cPos = horiz ? SampleColor(src, w, h, x + 1, y) : SampleColor(src, w, h, x, y + 1);
            Rgb cNeg = horiz ? SampleColor(src, w, h, x - 1, y) : SampleColor(src, w, h, x, y - 1);

            float wSum = bp + bn;
            float sc = (wSum > 1.0f) ? (1.0f / wSum) : 1.0f;
            float wp = bp * sc;
            float wn = bn * sc;
            float wc = std::max(1.0f - wp - wn, 0.0f);
            dst[y * w + x] = {
                orig.r * wc + cPos.r * wp + cNeg.r * wn,
                orig.g * wc + cPos.g * wp + cNeg.g * wn,
                orig.b * wc + cPos.b * wp + cNeg.b * wn
            };
        }
    }
}

inline void RunFullSmaa(const Rgb* src, Rgb* dst, int w, int h,
                        float thresh = 0.08f, float strength = 1.0f, float cornerPreserve = 0.25f) {
    std::vector<Edge> edges((size_t)w * (size_t)h);
    std::vector<Wt>   wts((size_t)w * (size_t)h);
    EdgePass(src, edges.data(), w, h, thresh, 2.0f);
    WeightsPass(edges.data(), wts.data(), w, h, cornerPreserve, strength);
    BlendPass(src, wts.data(), dst, w, h);
}

} // namespace smaa_math
} // namespace ub

#ifndef UNBOUND_OFFLINE_TEST

#include "effects.h"
#include "temporal_inputs.h"
#include "../core/core.h"
#include "shaders/smaa_edge.h"
#include "shaders/smaa_weights.h"
#include "shaders/smaa_blend.h"

namespace {

ub::RenderTarget g_rtCopy;    // resolved/copied source color of the finished 3D frame
ub::RenderTarget g_rtEdges;   // RG = (leftEdge, topEdge)
ub::RenderTarget g_rtWeights; // RGBA = (top, bottom, left, right) blend weights

// A depth buffer of our own, not the scene's: the first pass leaves a mark on the pixels on both sides of an edge. In the other passes the card then
// skips all others before their shader runs, and packs the few that are left together, instead of whole blocks waiting for one pixel.
IDirect3DSurface9* g_mask = nullptr;
IDirect3DDevice9*  g_maskDev = nullptr; UINT g_maskW = 0, g_maskH = 0;

IDirect3DDevice9*      g_psDev     = nullptr;
IDirect3DPixelShader9* g_psEdge    = nullptr;
IDirect3DPixelShader9* g_psWeights = nullptr;
IDirect3DPixelShader9* g_psBlend   = nullptr;

void OnReset() {
    g_rtCopy.Release();
    g_rtEdges.Release();
    g_rtWeights.Release();
    if (g_mask) { g_mask->Release(); g_mask = nullptr; }
    g_maskDev = nullptr;
    if (g_psEdge)    { g_psEdge->Release();    g_psEdge    = nullptr; }
    if (g_psWeights) { g_psWeights->Release(); g_psWeights = nullptr; }
    if (g_psBlend)   { g_psBlend->Release();   g_psBlend   = nullptr; }
    g_psDev = nullptr;
}

bool EnsureShaders(IDirect3DDevice9* dev) {
    if (g_psDev == dev && g_psEdge && g_psWeights && g_psBlend) return true;
    IDirect3DDevice9 *d0 = g_psDev, *d1 = g_psDev, *d2 = g_psDev;
    bool ok = ub::EnsurePixelShader(dev, d0, g_psEdge,    (const DWORD*)g_sh_smaa_edge)
           && ub::EnsurePixelShader(dev, d1, g_psWeights, (const DWORD*)g_sh_smaa_weights)
           && ub::EnsurePixelShader(dev, d2, g_psBlend,   (const DWORD*)g_sh_smaa_blend);
    g_psDev = ok ? dev : nullptr;
    return ok;
}

IDirect3DSurface9* Mask(IDirect3DDevice9* dev, UINT w, UINT h) {
    if (g_maskDev == dev && g_maskW == w && g_maskH == h) return g_mask;
    if (g_mask) { g_mask->Release(); g_mask = nullptr; }
    g_maskDev = dev; g_maskW = w; g_maskH = h;                          // tried once per device and size; without it everything works, only slower
    if (FAILED(dev->CreateDepthStencilSurface(w, h, D3DFMT_D16, D3DMULTISAMPLE_NONE, 0, FALSE, &g_mask, nullptr))) { g_mask = nullptr; ub::EffectNote("edge smoothing: no mask"); }
    return g_mask;
}

bool WantPostScene() {
    if (ub::temporalResolve && ub::temporalResolvedPresent == ub::Shared().presents) return false;
    return ub::g_smaaEnabled && ub::g_smaaStrength > 0.001f;
}

void OnPostScene(const ub::PostSceneContext& p) {
    if (!WantPostScene()) return;
    if (p.w < 16 || p.h < 16) return;
    if (!EnsureShaders(p.dev)) { ub::EffectNote("edge smoothing: shaders not accepted"); return; }

    // Allocate reusable targets at full surface dimensions so multi-view frames never reallocate.
    if (!g_rtCopy.Ensure(p.dev, p.targetW, p.targetH, p.targetFmt)) { ub::EffectNote("edge smoothing: no target g_rtCopy, format %d", (int)p.targetFmt); return; }
    if (!g_rtEdges.Ensure(p.dev, p.targetW, p.targetH, D3DFMT_A8R8G8B8)) { ub::EffectNote("edge smoothing: no target g_rtEdges, format %d", (int)p.targetFmt); return; }
    if (!g_rtWeights.Ensure(p.dev, p.targetW, p.targetH, D3DFMT_A8R8G8B8)) { ub::EffectNote("edge smoothing: no target g_rtWeights, format %d", (int)p.targetFmt); return; }

    IDirect3DSurface9* mask = Mask(p.dev, p.targetW, p.targetH);

    // Copy finished 3D picture into g_rtCopy (full resolve when MSAA, sub-rect copy otherwise).
    RECT viewRect{ p.x, p.y, p.x + p.w, p.y + p.h };
    HRESULT hr;
    if (p.isMSAA) {
        hr = p.dev->StretchRect(p.targetSurf, nullptr, g_rtCopy.surf, nullptr, D3DTEXF_NONE);
    } else {
        hr = p.dev->StretchRect(p.targetSurf, &viewRect, g_rtCopy.surf, &viewRect, D3DTEXF_NONE);
    }
    if (FAILED(hr)) { ub::EffectNote("edge smoothing: copy failed %X, format %d", (int)hr, (int)p.targetFmt); return; }
    ub::EffectNote("edge smoothing: on, %dx%d, format %d", p.w, p.h, (int)p.targetFmt);

    ub::DeviceStateGuard guard;
    guard.Begin(p.dev, 2, 2, 3);

    float invW = 1.0f / (float)p.targetW;
    float invH = 1.0f / (float)p.targetH;
    float uvX  = (float)p.x * invW;
    float uvY  = (float)p.y * invH;
    float uvW  = (float)p.w * invW;
    float uvH  = (float)p.h * invH;
    float uvClamp[4] = {
        ((float)p.x + 0.5f) * invW,
        ((float)p.y + 0.5f) * invH,
        ((float)(p.x + p.w) - 0.5f) * invW,
        ((float)(p.y + p.h) - 0.5f) * invH
    };

    D3DVIEWPORT9 vpView{ (DWORD)p.x, (DWORD)p.y, (DWORD)p.w, (DWORD)p.h, 0.0f, 1.0f };

    // Pass 1: Local-contrast-adapted luma edge detection. Only pixels next to an edge are written, in colour and in the mask.
    constexpr float kMark = 0.25f, kTest = 0.5f;                        // the cleared mask is 1
    {
        p.dev->SetRenderTarget(0, g_rtEdges.surf);
        p.dev->SetDepthStencilSurface(mask);
        p.dev->Clear(0, nullptr, D3DCLEAR_TARGET | (mask ? D3DCLEAR_ZBUFFER : 0), 0, 1.0f, 0);      // the whole target: nothing outside the view, too
        p.dev->SetRenderState(D3DRS_ZENABLE, mask != nullptr);
        p.dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        p.dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_ALWAYS);
        p.dev->SetViewport(&vpView);
        ub::SetSampler(p.dev, 0, g_rtCopy.tex, false);
        float psC[12] = {
            invW, invH, 0.0f, 0.0f,
            uvClamp[0], uvClamp[1], uvClamp[2], uvClamp[3],
            std::max(ub::g_smaaThreshold, 0.01f), 2.0f, 0.0f, 0.0f
        };
        p.dev->SetPixelShaderConstantF(0, psC, 3);
        ub::DrawFullscreen(p.dev, (UINT)p.w, (UINT)p.h, uvX, uvY, uvW, uvH, g_psEdge, kMark);
    }

    // Pass 2: Crossing-edge span search & analytical trapezoidal area weights.
    {
        p.dev->SetRenderTarget(0, g_rtWeights.surf);
        p.dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
        p.dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        p.dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_GREATEREQUAL);
        p.dev->SetViewport(&vpView);
        ub::SetSampler(p.dev, 0, g_rtEdges.tex, true);
        float psC[12] = {
            invW, invH, 0.0f, 0.0f,
            uvClamp[0], uvClamp[1], uvClamp[2], uvClamp[3],
            0.25f, std::min(std::max(ub::g_smaaStrength, 0.0f), 1.0f), 0.0f, 0.0f
        };
        p.dev->SetPixelShaderConstantF(0, psC, 3);
        ub::DrawFullscreen(p.dev, (UINT)p.w, (UINT)p.h, uvX, uvY, uvW, uvH, g_psWeights, kTest);
    }

    // Pass 3: Neighborhood blending back into the Viewport BackBuffer / targetSurf.
    {
        p.dev->SetRenderTarget(0, p.targetSurf);
        if (p.isMSAA) { p.dev->SetDepthStencilSurface(nullptr); p.dev->SetRenderState(D3DRS_ZENABLE, FALSE); }     // the mask does not fit there
        p.dev->SetViewport(&vpView);
        ub::SetSampler(p.dev, 0, g_rtCopy.tex, false);
        ub::SetSampler(p.dev, 1, g_rtWeights.tex, true);
        float psC[8] = {
            invW, invH, 0.0f, 0.0f,
            uvClamp[0], uvClamp[1], uvClamp[2], uvClamp[3]
        };
        p.dev->SetPixelShaderConstantF(0, psC, 2);
        ub::DrawFullscreen(p.dev, (UINT)p.w, (UINT)p.h, uvX, uvY, uvW, uvH, g_psBlend, kTest);
    }
    // Test runs only: 1 = show the edges found, 2 = show the blend weights.
    static const int show = ub::CfgInt("Harness", "ShowEdges", 0);
    if (show) p.dev->StretchRect(show == 1 ? g_rtEdges.surf : g_rtWeights.surf, &viewRect, p.targetSurf, &viewRect, D3DTEXF_NONE);
}

bool Early() {
    // A temporal choice still needs SMAA on rejected views and devices.
    ub::g_smaaEnabled = ub::CfgInt("Graphics","EdgeSmoothing",1) != 0;
    ub::g_smaaStrength  = ub::CfgFloat("Graphics", "EdgeSmoothingStrength", 1.0f);
    ub::g_smaaThreshold = ub::CfgFloat("Graphics", "EdgeSmoothingThreshold", 0.08f);

    ub::EffectHooks h{};
    h.wantPostScene = WantPostScene;
    h.onPostScene   = OnPostScene;
    h.onReset       = OnReset;
    ub::RegisterEffect(h);
    return true;
}



} // namespace

UB_MODULE(smooth_edges, "EdgeSmoothing", Early, nullptr, nullptr, nullptr);

#endif // UNBOUND_OFFLINE_TEST
