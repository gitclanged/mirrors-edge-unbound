// Half-resolution GTAO ambient occlusion + optional 25 cm sun contact shadows.
// Runs in SDPG_World after base pass, dynamic lights and modulated shadows, and strictly
// before height fog, translucency (glass/particles) and SDPG_Foreground (1P body).
// Multiplies onto live DefaultColor with RGB-only writes so MSAA subsamples and linear depth (.a) stay intact.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ub {

// ---- Settings (read at startup from [Graphics] in unbound.ini; AmbientOcclusion switches live in the menu) ----
bool  g_aoEnabled             = true;
float g_aoStrength            = 0.35f;  // the same everywhere: weaker in bright light made corners look splotchy
float g_aoRadius              = 60.0f;  // ~60 cm in Unreal Units
float g_aoMaxDistance         = 6000.0f;// 60 m cutoff (sky & far vista untouched)
bool  g_contactShadowsEnabled = true;
float g_contactShadowsStrength= 0.35f;  // subtle short contact shadow outdoors in sunlight
float g_contactShadowsLength  = 25.0f;  // 25 cm toward the sun

// ---- Pure C++ mirror of the GTAO + contact shadow + bilateral blur shader math (for offline tests) ----
namespace gtao_math {

constexpr float kPi     = 3.14159265f;
constexpr float kHalfPi = 1.57079633f;

struct Vec2 { float x, y; };
struct Vec3 { float x, y, z; };

inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float Saturate(float v) { return Clamp(v, 0.0f, 1.0f); }
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float Smoothstep(float e0, float e1, float x) {
    float t = Saturate((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}
inline float Frac(float x) { return x - std::floor(x); }
inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Sub(Vec3 a, Vec3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3 Add(Vec3 a, Vec3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3 Mul(Vec3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline Vec3 Cross(Vec3 a, Vec3 b) {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
inline float Len(Vec3 v) { return std::sqrt(Dot(v, v)); }
inline Vec3 Norm(Vec3 v) {
    float l = Len(v);
    return l > 1e-12f ? Mul(v, 1.0f / l) : Vec3{ 0.0f, 0.0f, -1.0f };
}

struct Params {
    int width = 0, height = 0;
    float proj00 = 1.0f, proj11 = 1.0f;
    float proj20 = 0.0f, proj21 = 0.0f;
    float radius = 60.0f;
    float maxDist = 6000.0f;
    float fadeStart = 4500.0f;
    float csStrength = 0.0f;
    float csRayLen = 25.0f;
    Vec3  sunView = { 0.0f, 1.0f, 0.0f };
    bool  everyFourth = true;           // taps from 16 pixels on look at every 4th pixel only, like the shader. Off only to compare in tests
};

inline Vec3 ViewPosFromUV(float u, float v, float depth, const Params& p) {
    float ndcX = u * 2.0f - 1.0f;
    float ndcY = 1.0f - v * 2.0f;
    return { (ndcX - p.proj20) * (depth / p.proj00),
             (ndcY - p.proj21) * (depth / p.proj11),
             depth };
}

inline float SampleDepthNearest(const float* depthBuf, int w, int h, float u, float v) {
    int ix = std::max(0, std::min(w - 1, (int)std::floor(u * w)));
    int iy = std::max(0, std::min(h - 1, (int)std::floor(v * h)));
    return depthBuf[iy * w + ix];
}

struct GtaoOut {
    float ao;
    float cs;
    Vec3  normal;
};

// Mirrors ao_gtao.hlsl pixel-for-pixel: the same places and the same math, only one tap after the other.
inline GtaoOut EvalPixel(const float* depthBuf, const float* lumaBuf, int px, int py, const Params& p) {
    int w = p.width, h = p.height;
    float texelX = 1.0f / (float)w;
    float texelY = 1.0f / (float)h;
    float u = ((float)px + 0.5f) * texelX;
    float v = ((float)py + 0.5f) * texelY;
    float minU = 0.5f * texelX, maxU = 1.0f - 0.5f * texelX;
    float minV = 0.5f * texelY, maxV = 1.0f - 0.5f * texelY;

    float zC = depthBuf[py * w + px];
    float baseLuma = lumaBuf ? lumaBuf[py * w + px] : 0.5f;
    if (zC <= 1.0f || zC >= p.maxDist) {
        return { 1.0f, 1.0f, { 0.0f, 0.0f, -1.0f } };
    }

    float uL = Clamp(u - texelX, minU, maxU), uR = Clamp(u + texelX, minU, maxU);
    float vU = Clamp(v - texelY, minV, maxV), vD = Clamp(v + texelY, minV, maxV);
    float zL = SampleDepthNearest(depthBuf, w, h, uL, v);
    float zR = SampleDepthNearest(depthBuf, w, h, uR, v);
    float zU = SampleDepthNearest(depthBuf, w, h, u, vU);
    float zD = SampleDepthNearest(depthBuf, w, h, u, vD);

    Vec3 P = ViewPosFromUV(u, v, zC, p);
    Vec3 V = Norm(Mul(P, -1.0f));

    Vec3 dPdx = (std::fabs(zR - zC) < std::fabs(zL - zC))
        ? Sub(ViewPosFromUV(uR, v, zR, p), P)
        : Sub(P, ViewPosFromUV(uL, v, zL, p));
    Vec3 dPdy = (std::fabs(zD - zC) < std::fabs(zU - zC))
        ? Sub(ViewPosFromUV(u, vD, zD, p), P)
        : Sub(P, ViewPosFromUV(u, vU, zU, p));

    Vec3 N = Cross(dPdx, dPdy);
    float nLenSq = Dot(N, N);
    N = (nLenSq > 1e-12f) ? Mul(N, 1.0f / std::sqrt(nLenSq)) : V;
    if (Dot(N, V) < 0.0f) N = Mul(N, -1.0f);

    float distFade = 1.0f - Smoothstep(p.fadeStart, p.maxDist, zC);
    float radUVx = (p.radius * 0.5f / zC) * p.proj00;
    float radUVy = (p.radius * 0.5f / zC) * p.proj11;
    float radMag = std::max(radUVx, radUVy);
    if (radMag > 0.25f) {
        float sc = 0.25f / radMag;
        radUVx *= sc; radUVy *= sc;
    }

    float screenRadPx = std::max(radUVx / texelX, radUVy / texelY);
    float pxFade = Smoothstep(0.75f, 2.0f, screenRadPx);

    float phi0 = kPi * Frac(52.9829189f * Frac((float)px * 0.06711056f + (float)py * 0.00583715f));
    float jitter = Frac((float)px * 0.75487767f + (float)py * 0.56984029f);

    float falloffStart = p.radius * 0.55f;
    float invFalloffRange = 1.0f / std::max(p.radius - falloffStart, 1e-3f);

    float occSum = 0.0f;

    for (int s = 0; s < 3; ++s) {
        float phi = (phi0 + (float)s * kPi) / 3.0f, cp = std::cos(phi), sp = std::sin(phi);
        float dirUVx = cp * radUVx;
        float dirUVy = sp * radUVy;

        float maxSinPos = 0.0f;
        float maxSinNeg = 0.0f;

        for (int step = 0; step < 4; ++step) {
            float t = ((float)step + 0.15f + 0.70f * jitter) * 0.25f;
            float fracStep = t * (t * 0.65f + 0.35f);
            float offX = dirUVx * fracStep;
            float offY = dirUVy * fracStep;
            float offLenPx = std::sqrt((offX / texelX) * (offX / texelX) + (offY / texelY) * (offY / texelY));
            if (offLenPx < 1.0f) {
                float sc = 1.0f / std::max(offLenPx, 1e-4f);
                offX *= sc; offY *= sc;
            }

            // Snap to an exact texel center so that point-sampled depth matches the ray, far away to the nearest of every 4th pixel (2, 6, 10, ...).
            const bool far4 = p.everyFourth && fracStep * std::max(radUVx / texelX, radUVy / texelY) >= 16.0f;
            auto snap = [&](float at, float texel, float lo, float hi) {
                return far4 ? (std::floor(Clamp(at, lo, hi) / texel * 0.25f - 0.125f) * 4.0f + 2.5f) * texel : Clamp((std::floor(at / texel) + 0.5f) * texel, lo, hi);
            };
            float up = snap(u + offX, texelX, minU, maxU), vp = snap(v + offY, texelY, minV, maxV);
            float zPos = SampleDepthNearest(depthBuf, w, h, up, vp);
            if (zPos > 1.0f && zPos < p.maxDist) {
                Vec3 Dp = Sub(ViewPosFromUV(up, vp, zPos, p), P);
                float distP = Len(Dp);
                if (distP > 1e-3f && distP < p.radius) {
                    float fall = Saturate((distP - falloffStart) * invFalloffRange);
                    float sinH = Saturate(Dot(Dp, N) / distP) * (1.0f - fall * fall);
                    maxSinPos = std::max(maxSinPos, sinH);
                }
            }

            float un = snap(u - offX, texelX, minU, maxU), vn = snap(v - offY, texelY, minV, maxV);
            float zNeg = SampleDepthNearest(depthBuf, w, h, un, vn);
            if (zNeg > 1.0f && zNeg < p.maxDist) {
                Vec3 Dn = Sub(ViewPosFromUV(un, vn, zNeg, p), P);
                float distN = Len(Dn);
                if (distN > 1e-3f && distN < p.radius) {
                    float fall = Saturate((distN - falloffStart) * invFalloffRange);
                    float sinH = Saturate(Dot(Dn, N) / distN) * (1.0f - fall * fall);
                    maxSinNeg = std::max(maxSinNeg, sinH);
                }
            }
        }

        occSum += maxSinPos + maxSinNeg;
    }

    float ao = Saturate(1.0f - occSum / 6.0f);
    ao = Lerp(1.0f, ao, distFade * pxFade);

    float cs = 1.0f;
    if (p.csStrength > 0.001f && zC < 4500.0f && baseLuma > 0.08f) {
        float NdotL = Dot(N, p.sunView);
        if (NdotL > 0.03f) {
            float thicknessBias = std::max(1.25f, 0.0045f * zC);
            float maxThickness = 22.0f;
            float maxHit = 0.0f;
            for (int k = 0; k < 4; ++k) {
                float tk = ((float)k + 0.25f + 0.50f * jitter) * 0.25f;
                Vec3 Ps = Add(P, Mul(p.sunView, tk * p.csRayLen));
                if (Ps.z > 2.0f) {
                    float ndcSx = (Ps.x / Ps.z) * p.proj00 + p.proj20;
                    float ndcSy = (Ps.y / Ps.z) * p.proj11 + p.proj21;
                    float uS = ndcSx * 0.5f + 0.5f;
                    float vS = 0.5f - ndcSy * 0.5f;
                    if (uS >= minU && uS <= maxU && vS >= minV && vS <= maxV) {
                        float zS = SampleDepthNearest(depthBuf, w, h, uS, vS);
                        float dz = Ps.z - zS;
                        if (dz > thicknessBias && dz < maxThickness) {
                            float hit = Smoothstep(thicknessBias, thicknessBias * 2.5f, dz)
                                      * (1.0f - Smoothstep(maxThickness * 0.55f, maxThickness, dz))
                                      * (1.0f - tk * tk);
                            maxHit = std::max(maxHit, hit);
                        }
                    }
                }
            }
            float sunMask = Smoothstep(0.03f, 0.25f, NdotL)
                          * Smoothstep(0.10f, 0.45f, baseLuma)
                          * (1.0f - Smoothstep(2500.0f, 4500.0f, zC));
            cs = 1.0f - Saturate(maxHit * p.csStrength * sunMask);
        }
    }

    return { ao, cs, N };
}

} // namespace gtao_math
} // namespace ub

#ifndef UNBOUND_OFFLINE_TEST

#include "effects.h"
#include "../core/core.h"
#ifndef UB_DEVICE_TEST
#include "shaders/ao_downsample.h"
#include "shaders/ao_gtao.h"
#include "shaders/ao_blur.h"
#include "shaders/ao_apply.h"
#endif

namespace {

ub::RenderTarget g_rtDepth; // half-res linear depth, R32F, and below it a small picture of every 4th pixel
ub::RenderTarget g_rtAoA;   // half-res A8R8G8B8: shading, contact shadow, depth in two bytes
ub::RenderTarget g_rtAoB;   // half-res blur ping-pong

IDirect3DDevice9* g_psDev = nullptr;
IDirect3DPixelShader9* g_psDownsample = nullptr;
IDirect3DPixelShader9* g_psGtao       = nullptr;
IDirect3DPixelShader9* g_psBlur       = nullptr;
IDirect3DPixelShader9* g_psApply      = nullptr;

void OnReset() {
    g_rtDepth.Release();
    g_rtAoA.Release();
    g_rtAoB.Release();
    if (g_psDownsample) { g_psDownsample->Release(); g_psDownsample = nullptr; }
    if (g_psGtao)       { g_psGtao->Release();       g_psGtao       = nullptr; }
    if (g_psBlur)       { g_psBlur->Release();       g_psBlur       = nullptr; }
    if (g_psApply)      { g_psApply->Release();      g_psApply      = nullptr; }
    g_psDev = nullptr;
}

bool EnsureShaders(IDirect3DDevice9* dev) {
    if (g_psDev == dev && g_psDownsample && g_psGtao && g_psBlur && g_psApply) return true;
    IDirect3DDevice9 *d0 = g_psDev, *d1 = g_psDev, *d2 = g_psDev, *d3 = g_psDev;
    bool ok = ub::EnsurePixelShader(dev, d0, g_psDownsample, (const DWORD*)g_sh_ao_downsample)
           && ub::EnsurePixelShader(dev, d1, g_psGtao,       (const DWORD*)g_sh_ao_gtao)
           && ub::EnsurePixelShader(dev, d2, g_psBlur,       (const DWORD*)g_sh_ao_blur)
           && ub::EnsurePixelShader(dev, d3, g_psApply,      (const DWORD*)g_sh_ao_apply);
    g_psDev = ok ? dev : nullptr;
    return ok;
}

bool WantPreFog() {
    bool wantAo = ub::g_aoEnabled && ub::g_aoStrength > 0.001f;
    bool wantCs = ub::g_aoEnabled && ub::g_contactShadowsEnabled && ub::g_contactShadowsStrength > 0.001f;
    return wantAo || wantCs;
}

bool OnPreFog(const ub::ViewContext& v) {
    float aoStr = (ub::g_aoEnabled && ub::g_aoStrength > 0.001f) ? ub::g_aoStrength : 0.0f;
    float csStr = (ub::g_aoEnabled && ub::g_contactShadowsEnabled && ub::g_contactShadowsStrength > 0.001f && v.hasSun)
        ? ub::g_contactShadowsStrength : 0.0f;
    if (aoStr <= 0.001f && csStr <= 0.001f) return false;

    UINT texW = std::max(v.bufW / 2u, 1u);
    UINT texH = std::max(v.bufH / 2u, 1u);
    UINT halfW = std::max((UINT)v.rtW / 2u, 1u);
    UINT halfH = std::max((UINT)v.rtH / 2u, 1u);
    if (halfW > texW) halfW = texW;
    if (halfH > texH) halfH = texH;
    if (halfW < 16 || halfH < 16) return false;

    if (!EnsureShaders(v.dev)) return false;
    const UINT depthH = texH + (texH + 3) / 4;                                                   // room for the small picture below
    // Release clears owner and format on reset. Keep a successful fallback even across resizes.
    const bool wide = g_rtDepth.owner == v.dev && g_rtDepth.fmt == D3DFMT_G32R32F;
    if (!g_rtDepth.Ensure(v.dev, texW, depthH, wide ? D3DFMT_G32R32F : D3DFMT_R32F) &&
        !g_rtDepth.Ensure(v.dev, texW, depthH, wide ? D3DFMT_R32F : D3DFMT_G32R32F)) {
        ub::EffectNote("ambient shading: no target for depth");
        return false;
    }
    if (!g_rtAoA.Ensure(v.dev, texW, texH, D3DFMT_A8R8G8B8)) return false;
    if (!g_rtAoB.Ensure(v.dev, texW, texH, D3DFMT_A8R8G8B8)) return false;

    IDirect3DTexture9* depth = ub::CopySceneDepth(v.dev, v.bufW, v.bufH); if (!depth) return false;

    ub::DeviceStateGuard guard;
    guard.Begin(v.dev, 2, 2, 8);

    float invBufW = 1.0f / (float)v.bufW;
    float invBufH = 1.0f / (float)v.bufH;
    float invTexW = 1.0f / (float)texW;
    float invTexH = 1.0f / (float)texH;

    float sceneUvX = (float)v.rtX * invBufW;
    float sceneUvY = (float)v.rtY * invBufH;
    float sceneUvW = (float)v.rtW * invBufW;
    float sceneUvH = (float)v.rtH * invBufH;

    float viewScaleX = (float)halfW * invTexW;
    float viewScaleY = (float)halfH * invTexH;
    // Keeps the blur inside a view that is smaller than the texture. Where the view ends with the texture, the sampler repeats the last pixel.
    const float blurClamp[4] = { -1.0f, -1.0f, halfW == texW ? 2.0f : ((float)halfW - 0.5f) * invTexW, halfH == texH ? 2.0f : ((float)halfH - 0.5f) * invTexH };
    float maxDist = std::max(ub::g_aoMaxDistance, 200.0f);

    D3DVIEWPORT9 vpHalf{ 0, 0, halfW, halfH, 0.0f, 1.0f };

    // Pass 1: Half-res exact 32-bit linear depth gather (INTZ -> R32F, zero SceneColor reads).
    {
        v.dev->SetRenderTarget(0, g_rtDepth.surf);
        v.dev->SetViewport(&vpHalf);
        ub::SetSampler(v.dev, 0, depth, false);
        float psC[12] = {
            0.5f * invBufW, 0.5f * invBufH, 0.0f, 0.0f,
            ((float)v.rtX + 0.5f) * invBufW,
            ((float)v.rtY + 0.5f) * invBufH,
            ((float)(v.rtX + v.rtW) - 0.5f) * invBufW,
            ((float)(v.rtY + v.rtH) - 0.5f) * invBufH,
            v.depthA, v.depthB, 0.0f, 0.0f
        };
        v.dev->SetPixelShaderConstantF(0, psC, 3);
        ub::DrawFullscreen(v.dev, halfW, halfH, sceneUvX, sceneUvY, sceneUvW, sceneUvH, g_psDownsample);
        // The third of every four of these pixels once more, as a small picture below. Drawn from the source in the same pass: nothing to wait for.
        const UINT w = (halfW + 3) / 4, h = (halfH + 3) / 4; const float stepX = sceneUvW / (float)halfW, stepY = sceneUvH / (float)halfH;
        const D3DVIEWPORT9 vpSmall{ 0, texH, w, h, 0.0f, 1.0f };
        v.dev->SetViewport(&vpSmall);
        ub::DrawFullscreen(v.dev, w, h, sceneUvX + stepX * 0.5f, sceneUvY + stepY * 0.5f, stepX * (float)(4 * w), stepY * (float)(4 * h), g_psDownsample);
    }

    // Pass 2: Half-res GTAO (3 dirs x 4 steps) + optional 25 cm sun contact shadows -> A8R8G8B8.
    {
        v.dev->SetRenderTarget(0, g_rtAoA.surf);
        v.dev->SetViewport(&vpHalf);
        ub::SetSampler(v.dev, 0, g_rtDepth.tex, false);
        if (csStr > 0.001f) {
            ub::SetSampler(v.dev, 1, v.sceneColorTex, true);
        }
        const float invP00 = 1.0f / v.proj00, invP11 = 1.0f / v.proj11, hw = (float)halfW, hh = (float)halfH;
        const float radius = std::max(ub::g_aoRadius, 5.0f), radX = 0.5f * radius * v.proj00, radY = 0.5f * radius * v.proj11;
        const float psC[32] = {
            // c0: half-res pixel -> view ray XY
            2.0f * invP00 / hw, -2.0f * invP11 / hh, (-1.0f - v.proj20) * invP00, (1.0f - v.proj21) * invP11,
            // c1: radius in pixels at depth 1, depth where it reaches a quarter of the view, csStrength
            radX * hw, radY * hh, std::max(radX * viewScaleX, radY * viewScaleY) / (0.25f * std::min(viewScaleX, viewScaleY)), csStr,
            // c2: texel of the depth, csRayLen, row of the small picture
            invTexW, 1.0f / (float)depthH, std::max(ub::g_contactShadowsLength, 1.0f), (float)texH,
            // c3: first and last pixel centre
            0.5f, 0.5f, hw - 0.5f, hh - 0.5f,
            // c4: aoParams
            radius, maxDist, maxDist * 0.75f, 1.0f / maxDist,
            // c5: sunView
            v.sunDirView[0], v.sunDirView[1], v.sunDirView[2], 0.0f,
            // c6: contact shadow projection to half-res pixels
            0.5f * v.proj00 * hw, -0.5f * v.proj11 * hh, (0.5f + 0.5f * v.proj20) * hw, (0.5f - 0.5f * v.proj21) * hh,
            // c7: half-res pixel -> SceneColor UV (for sunlit contact shadow bilinear luma tap)
            sceneUvW / hw, sceneUvH / hh, sceneUvX, sceneUvY
        };
        v.dev->SetPixelShaderConstantF(0, psC, 8);
        ub::DrawFullscreen(v.dev, halfW, halfH, 0.0f, 0.0f, hw, hh, g_psGtao);
    }

    // Pass 3a: Edge-aware bilateral blur (horizontal, A8R8G8B8, dynamic sky early-out).
    {
        v.dev->SetRenderTarget(0, g_rtAoB.surf);
        v.dev->SetViewport(&vpHalf);
        ub::SetSampler(v.dev, 0, g_rtAoA.tex, true);
        float psC[8] = {
            invTexW, 0.0f, maxDist, maxDist * (1.0f / 255.0f),
            blurClamp[0], blurClamp[1], blurClamp[2], blurClamp[3]
        };
        v.dev->SetPixelShaderConstantF(0, psC, 2);
        ub::DrawFullscreen(v.dev, halfW, halfH, 0.0f, 0.0f, viewScaleX, viewScaleY, g_psBlur);
    }

    // Pass 3b: Edge-aware bilateral blur (vertical, A8R8G8B8, dynamic sky early-out).
    {
        v.dev->SetRenderTarget(0, g_rtAoA.surf);
        v.dev->SetViewport(&vpHalf);
        ub::SetSampler(v.dev, 0, g_rtAoB.tex, true);
        float psC[8] = {
            0.0f, invTexH, maxDist, maxDist * (1.0f / 255.0f),
            blurClamp[0], blurClamp[1], blurClamp[2], blurClamp[3]
        };
        v.dev->SetPixelShaderConstantF(0, psC, 2);
        ub::DrawFullscreen(v.dev, halfW, halfH, 0.0f, 0.0f, viewScaleX, viewScaleY, g_psBlur);
    }

    // Pass 4: Full-res bilateral upsample + multiplicative blend onto DefaultColor.
    // Uses hardware Early-Z against the bound scene depth buffer to cull sky & >maxDist before PS,
    // and discards unoccluded open surfaces before reading INTZ or blending MSAA FP16 color.
    {
        D3DVIEWPORT9 vpFull{ (DWORD)v.rtX, (DWORD)v.rtY, (DWORD)v.rtW, (DWORD)v.rtH, 0.0f, 1.0f };
        v.dev->SetRenderTarget(0, v.sceneColorSurf);
        v.dev->SetViewport(&vpFull);

        float zQuad = 0.0f;
        bool useEarlyZ = (guard.ds != nullptr && guard.rt0 == v.sceneColorSurf &&
                          v.depthA < -1e-4f && v.depthB > 0.5f && v.depthB <= 1.0005f);
        if (useEarlyZ) {
            zQuad = std::clamp(v.depthB + v.depthA / maxDist + 1e-5f, 0.0f, 1.0f);
            v.dev->SetDepthStencilSurface(guard.ds);
            v.dev->SetRenderState(D3DRS_ZENABLE, TRUE);
            v.dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
            v.dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_GREATEREQUAL);
        }

        v.dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        v.dev->SetRenderState(D3DRS_SRCBLEND,  D3DBLEND_ZERO);
        v.dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR);
        v.dev->SetRenderState(D3DRS_COLORWRITEENABLE,
                              D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);

        ub::SetSampler(v.dev, 0, depth, false);
        ub::SetSampler(v.dev, 1, g_rtAoA.tex, true);
        const float hw = (float)halfW, hh = (float)halfH;
        const float psC[16] = {
            invTexW, invTexH, aoStr, 0.0f,
            0.5f, 0.5f, hw - 0.5f, hh - 0.5f,
            sceneUvW / hw, sceneUvH / hh, sceneUvX, sceneUvY,
            v.depthA, v.depthB, maxDist, maxDist * (1.0f / 255.0f)
        };
        v.dev->SetPixelShaderConstantF(0, psC, 4);
        ub::DrawFullscreen(v.dev, (UINT)v.rtW, (UINT)v.rtH, 0.0f, 0.0f, hw, hh, g_psApply, zQuad);
    }

    ub::EffectNote("ambient shading: %ux%u", halfW, halfH);
    return true;
}

bool Early() {
    ub::g_aoEnabled              = ub::CfgBool ("Graphics", "AmbientOcclusion", true);
    ub::g_aoStrength             = ub::CfgFloat("Graphics", "AmbientOcclusionStrength", 0.35f);
    ub::g_aoRadius               = ub::CfgFloat("Graphics", "AmbientOcclusionRadius", 60.0f);
    ub::g_aoMaxDistance          = ub::CfgFloat("Graphics", "AmbientOcclusionMaxDistance", 6000.0f);
    ub::g_contactShadowsEnabled  = ub::CfgBool ("Graphics", "ContactShadows", true);
    ub::g_contactShadowsStrength = ub::CfgFloat("Graphics", "ContactShadowsStrength", 0.35f);
    ub::g_contactShadowsLength   = ub::CfgFloat("Graphics", "ContactShadowsLength", 25.0f);

    ub::EffectHooks h{};
    h.wantPreFog = WantPreFog;
    h.onPreFog   = OnPreFog;
    h.onReset    = OnReset;
    ub::RegisterEffect(h);
    return true;
}

void Ready() { ub::RegisterMenuSetting("Graphics", "AmbientOcclusion", [](const char* v) { ub::g_aoEnabled = *v != '0'; }); }

} // namespace

UB_MODULE(ambient, "AmbientOcclusion", Early, Ready, nullptr, nullptr);

#endif // UNBOUND_OFFLINE_TEST
