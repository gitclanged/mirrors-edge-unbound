// HDR output and stock-preserving tone-map extension for Mirror's Edge (1.0.1.0).
//
// Pipeline:
//   - Linear 16-bit float SceneColor enters TdToneMapping (0x12D64E0).
//   - When HDR is active (DXVK + FP16 BackBuffer + Windows HDR on for the active monitor + user enabled),
//     TdToneMapping's draw calls (0x12D7EC0 to BackBuffer, 0x12D7F95 to DefaultColorUI FP16) run
//     tonemap_hdr.hlsl: stock output below white by default, C1-smooth monotone rational shoulder
//     above white in Extended sRGB up to Peak / PaperWhite.
//   - HUD, menus, subtitles, Bink movies and post-tonemap screen effects render into the FP16 backbuffer
//     in standard sRGB [0, 1], so they appear at exact Paper White with zero extra passes.
//   - DXVK's existing swapchain blitter decodes Extended sRGB * (PaperWhite / 80) to linear scRGB
//     (VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT) or Rec.2020 HDR10 PQ + 10-bit triangular dither
//     (VK_COLOR_SPACE_HDR10_ST2084_EXT), without adding swapchain frames or changing present mode.
//   - SDR uses the stock shader unless true black or native 8-bit dithering needs the replacement.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ub::hdr_math {

struct Mode { bool hdr, trueBlack; };
inline Mode ParseMode(const char* value) {
    if (!_stricmp(value, "auto-black")) return {true, true};
    if (!_stricmp(value, "off-black")) return {false, true};
    return {_stricmp(value, "off") && _stricmp(value, "0") && _stricmp(value, "false"), false};
}

struct Vec3 {
    float r, g, b;
};

struct GradeParams {
    Vec3  shadowsOverHighlights = { 0.0f, 0.0f, 0.0f };
    float oneMinusDesaturation  = 1.0f;
    Vec3  inverseHighlights     = { 1.0f, 1.0f, 1.0f };
    Vec3  midTones              = { 1.0f, 1.0f, 1.0f };
    Vec3  scaledLumaWeights     = { 0.0f, 0.0f, 0.0f };
    Vec3  gammaColorScale       = { 1.0f, 1.0f, 1.0f };
    float inverseDisplayGamma   = 1.0f / 2.2f;
    Vec3  gammaOverlayColor     = { 0.0f, 0.0f, 0.0f };
};

// 16-segment piecewise-linear RGB lookup matching ColorCurvesKTexture / ColorCurvesMTexture.
struct Curve16 {
    float rk[16], rm[16];
    float gk[16], gm[16];
    float bk[16], bm[16];

    static Curve16 Identity() {
        Curve16 c{};
        for (int i = 0; i < 16; ++i) {
            c.rk[i] = c.gk[i] = c.bk[i] = 1.0f;
            c.rm[i] = c.gm[i] = c.bm[i] = 0.0f;
        }
        return c;
    }
};

inline float Clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

inline float SrgbToLinearExtScalar(float c) {
    float a = c > 0.0f ? c : 0.0f;
    if (a <= 0.04045f) return a / 12.92f;
    return std::pow((a + 0.055f) / 1.055f, 2.4f);
}

inline float LinearToSrgbExtScalar(float l) {
    float a = l > 0.0f ? l : 0.0f;
    if (a <= 0.0031308f) return a * 12.92f;
    return 1.055f * std::pow(a, 1.0f / 2.4f) - 0.055f;
}

inline Vec3 SrgbToLinearExt(Vec3 c) {
    return { SrgbToLinearExtScalar(c.r), SrgbToLinearExtScalar(c.g), SrgbToLinearExtScalar(c.b) };
}

inline Vec3 LinearToSrgbExt(Vec3 l) {
    return { LinearToSrgbExtScalar(l.r), LinearToSrgbExtScalar(l.g), LinearToSrgbExtScalar(l.b) };
}

inline Vec3 NitsToScRgb(Vec3 nits) {
    return { nits.r / 80.0f, nits.g / 80.0f, nits.b / 80.0f };
}

inline Vec3 ScRgbToNits(Vec3 sc) {
    return { sc.r * 80.0f, sc.g * 80.0f, sc.b * 80.0f };
}

// Rec.709 -> Rec.2020 matrix matching DXVK dxvk_color_space.glsl (xyz_to_rec2020 * rec709_to_xyz).
inline Vec3 Rec709ToRec2020(Vec3 c) {
    // Column-major matrices from DXVK:
    // rec709_to_xyz:
    float x = 0.4123908f * c.r + 0.3575843f * c.g + 0.1804808f * c.b;
    float y = 0.2126390f * c.r + 0.7151687f * c.g + 0.0721923f * c.b;
    float z = 0.0193308f * c.r + 0.1191948f * c.g + 0.9505322f * c.b;
    // xyz_to_rec2020:
    return {
         1.7166512f * x - 0.3556708f * y - 0.2533663f * z,
        -0.6666844f * x + 1.6164812f * y + 0.0157685f * z,
         0.0176399f * x - 0.0427706f * y + 0.9421031f * z,
    };
}

inline float NitsToPqScalar(float nits) {
    constexpr float c1 = 0.8359375f;
    constexpr float c2 = 18.8515625f;
    constexpr float c3 = 18.6875f;
    constexpr float m1 = 0.1593017578125f;
    constexpr float m2 = 78.84375f;
    float y = Clamp01(nits / 10000.0f);
    float ym1 = std::pow(y, m1);
    return std::pow((c1 + c2 * ym1) / (1.0f + c3 * ym1), m2);
}

inline float PqToNitsScalar(float pq) {
    constexpr float c1 = 0.8359375f;
    constexpr float c2 = 18.8515625f;
    constexpr float c3 = 18.6875f;
    constexpr float m1 = 0.1593017578125f;
    constexpr float m2 = 78.84375f;
    float pm2 = std::pow(Clamp01(pq), 1.0f / m2);
    float num = std::max(pm2 - c1, 0.0f);
    float den = std::max(c2 - c3 * pm2, 1e-12f);
    return 10000.0f * std::pow(num / den, 1.0f / m1);
}

inline Vec3 NitsToPq(Vec3 nits) {
    return { NitsToPqScalar(nits.r), NitsToPqScalar(nits.g), NitsToPqScalar(nits.b) };
}

inline Vec3 PqToNits(Vec3 pq) {
    return { PqToNitsScalar(pq.r), PqToNitsScalar(pq.g), PqToNitsScalar(pq.b) };
}

// Point-sampled 16-texel 1D lookup matching D3D9 ColorCurves textures (u = saturate(x * 15/16)).
inline float SampleCurve16(const float k[16], const float m[16], float x) {
    float u = Clamp01(x * (15.0f / 16.0f));
    int idx = (int)std::floor(u * 16.0f);
    if (idx < 0) idx = 0;
    if (idx > 15) idx = 15;
    return x * k[idx] + m[idx];
}

// Exact mirror of stock TdToneMappingPixelShader.usf (pre-clamped output before target saturation).
inline Vec3 EvalStockToneMapRaw(Vec3 exposed, const GradeParams& g, const Curve16& c) {
    float sr = Clamp01(exposed.r), sg = Clamp01(exposed.g), sb = Clamp01(exposed.b);
    float gr = std::pow(std::max(std::fabs(sr * g.inverseHighlights.r - g.shadowsOverHighlights.r), 1e-4f), g.midTones.r);
    float gg = std::pow(std::max(std::fabs(sg * g.inverseHighlights.g - g.shadowsOverHighlights.g), 1e-4f), g.midTones.g);
    float gb = std::pow(std::max(std::fabs(sb * g.inverseHighlights.b - g.shadowsOverHighlights.b), 1e-4f), g.midTones.b);

    float luma = gr * g.scaledLumaWeights.r + gg * g.scaledLumaWeights.g + gb * g.scaledLumaWeights.b;
    float mr = g.gammaOverlayColor.r + gr * g.oneMinusDesaturation + luma;
    float mg = g.gammaOverlayColor.g + gg * g.oneMinusDesaturation + luma;
    float mb = g.gammaOverlayColor.b + gb * g.oneMinusDesaturation + luma;

    float gir = Clamp01(mr * g.gammaColorScale.r);
    float gig = Clamp01(mg * g.gammaColorScale.g);
    float gib = Clamp01(mb * g.gammaColorScale.b);

    float gor = std::pow(std::max(gir, 1e-4f), g.inverseDisplayGamma);
    float gog = std::pow(std::max(gig, 1e-4f), g.inverseDisplayGamma);
    float gob = std::pow(std::max(gib, 1e-4f), g.inverseDisplayGamma);

    return {
        SampleCurve16(c.rk, c.rm, gor),
        SampleCurve16(c.gk, c.gm, gog),
        SampleCurve16(c.bk, c.bm, gob),
    };
}

inline Vec3 EvalStockToneMap(Vec3 exposed, const GradeParams& g, const Curve16& c) {
    Vec3 raw = EvalStockToneMapRaw(exposed, g, c);
    return { Clamp01(raw.r), Clamp01(raw.g), Clamp01(raw.b) };
}

// Exact mirror of src/render/shaders/tonemap_hdr.hlsl (Extended sRGB output).
inline Vec3 EvalHdrToneMap(Vec3 exposed, const GradeParams& g, const Curve16& c, float peakRatio) {
    Vec3 expPos = { std::max(exposed.r, 0.0f), std::max(exposed.g, 0.0f), std::max(exposed.b, 0.0f) };
    Vec3 sdrOut = EvalStockToneMapRaw(expPos, g, c);
    Vec3 sdrClamped = { Clamp01(sdrOut.r), Clamp01(sdrOut.g), Clamp01(sdrOut.b) };

    float grU = std::pow(std::max(std::fabs(expPos.r * g.inverseHighlights.r - g.shadowsOverHighlights.r), 1e-4f), g.midTones.r);
    float ggU = std::pow(std::max(std::fabs(expPos.g * g.inverseHighlights.g - g.shadowsOverHighlights.g), 1e-4f), g.midTones.g);
    float gbU = std::pow(std::max(std::fabs(expPos.b * g.inverseHighlights.b - g.shadowsOverHighlights.b), 1e-4f), g.midTones.b);

    float lumaU = grU * g.scaledLumaWeights.r + ggU * g.scaledLumaWeights.g + gbU * g.scaledLumaWeights.b;
    float mrU = g.gammaOverlayColor.r + grU * g.oneMinusDesaturation + lumaU;
    float mgU = g.gammaOverlayColor.g + ggU * g.oneMinusDesaturation + lumaU;
    float mbU = g.gammaOverlayColor.b + gbU * g.oneMinusDesaturation + lumaU;

    float linU[3] = {
        std::max(mrU * g.gammaColorScale.r, 0.0f),
        std::max(mgU * g.gammaColorScale.g, 0.0f),
        std::max(mbU * g.gammaColorScale.b, 0.0f),
    };
    float sdrArr[3]     = { sdrOut.r, sdrOut.g, sdrOut.b };
    float clampedArr[3] = { sdrClamped.r, sdrClamped.g, sdrClamped.b };
    float res[3]        = {};

    for (int i = 0; i < 3; ++i) {
        float baseLin  = SrgbToLinearExtScalar(clampedArr[i]);
        float exCurve  = std::max(SrgbToLinearExtScalar(std::max(sdrArr[i], 0.0f)) - 1.0f, 0.0f);
        float exScene  = std::max(linU[i] - 1.0f, 0.0f);
        float ex       = exCurve + exScene;
        float headroom = std::max(peakRatio - baseLin, 0.0f);
        float hdrLin   = baseLin + (headroom * ex) / std::max(headroom + ex, 1e-6f);
        float hdrEnc   = LinearToSrgbExtScalar(hdrLin);
        res[i]         = (ex >= 1e-7f) ? hdrEnc : clampedArr[i];
    }
    return { res[0], res[1], res[2] };
}

// Mirror the optional fade to zero in tonemap_hdr.hlsl before output dithering.
inline Vec3 TrueBlack(Vec3 out, Vec3 exposed, const GradeParams& g) {
    auto light = [](float scene, float overlay, float scale) {
        return (std::max(scene, 0.f) + std::fabs(overlay)) * scale;
    };
    float r = light(exposed.r, g.gammaOverlayColor.r, g.gammaColorScale.r);
    float b = light(exposed.b, g.gammaOverlayColor.b, g.gammaColorScale.b);
    float green = light(exposed.g, g.gammaOverlayColor.g, g.gammaColorScale.g);
    float t = Clamp01(std::max({r, green, b}) * 10000.f);
    float gain = t * (2.f - t);
    return {out.r * gain, out.g * gain, out.b * gain};
}

// Exact mirror of DXVK final present pass for Extended sRGB -> scRGB.
inline Vec3 EncodeScRgb(Vec3 extSrgb, float paperWhiteNits) {
    Vec3 lin = SrgbToLinearExt(extSrgb);
    float s = paperWhiteNits / 80.0f;
    return { lin.r * s, lin.g * s, lin.b * s };
}

// Exact mirror of DXVK final present pass for Extended sRGB -> HDR10 ST.2084 PQ.
inline Vec3 EncodeHdr10Pq(Vec3 extSrgb, float paperWhiteNits) {
    Vec3 sc  = EncodeScRgb(extSrgb, paperWhiteNits);
    Vec3 r20 = Rec709ToRec2020(sc);
    r20 = { std::max(r20.r, 0.0f), std::max(r20.g, 0.0f), std::max(r20.b, 0.0f) };
    return NitsToPq(ScRgbToNits(r20));
}

// Spatial triangular Interleaved Gradient Noise in [-1, +1] (frame-rate independent).
inline float TriangularIgn(float x, float y) {
    float inner = x * 0.06711056f + y * 0.00583715f;
    inner -= std::floor(inner);
    float u = 52.9829189f * inner;
    u -= std::floor(u);
    float orig = u * 2.0f - 1.0f;
    float sgn  = (orig >= 0.0f) ? 1.0f : -1.0f;
    return sgn * (1.0f - std::sqrt(std::max(1.0f - std::fabs(orig), 0.0f)));
}

inline Vec3 ApplyDitherUnorm(Vec3 c, float x, float y, float ditherScale) {
    if (ditherScale <= 0.0f) return { Clamp01(c.r), Clamp01(c.g), Clamp01(c.b) };
    float tri = TriangularIgn(x, y);
    auto d = [&](float v) {
        float mask = (v >= 1e-6f && v <= 1.0f - 1e-6f) ? 1.0f : 0.0f;
        return Clamp01(v + tri * ditherScale * mask);
    };
    return { d(c.r), d(c.g), d(c.b) };
}

inline float EffectivePeak(float configuredPeak, float displayPeak, float paperWhite) {
    float pw = std::clamp(paperWhite, 80.0f, 500.0f);
    float pk = (configuredPeak > 0.0f) ? configuredPeak : (displayPeak > 0.0f ? displayPeak : 400.0f);
    return std::clamp(pk, pw, 10000.0f);
}

} // namespace ub::hdr_math

#ifndef UB_HDR_TEST_ONLY

#include "../core/core.h"
#include <d3d9.h>
#include <dxgi1_6.h>
#include <vector>
#ifndef UB_DEVICE_TEST
#include "shaders/tonemap_hdr.h"
#endif

namespace ub {

// Settings read at startup from [Graphics] in unbound.ini (restart required).
bool  g_hdrEnabled    = true;
bool  g_trueBlack     = false;
float g_hdrPaperWhite = 0.0f;   // [Graphics] PaperWhite (nits), 0 = the one set in Windows
float g_hdrPeak       = 0.0f;   // [Graphics] Peak (0 = query display)
int   g_hdrOutputMode = 0;      // [Graphics] HDROutput: 0=auto, 1=scrgb, 2=hdr10

// Bridges implemented in src/render/precision.cpp.
bool      PrecisionIsDxvk();
D3DFORMAT PrecisionBackBufferFormat();
bool      PrecisionHasDxvkOutput();
float     PrecisionNativeDitherStep8();
void      PrecisionPushDxvkOutput(float paperWhiteNits, int encodeMode);
int       PrecisionGetDxvkOutputStatus();
void      PrecisionSyncRuntime();

namespace {

// Vulkan constants matching DXVK's ID3D9VkExtSwapchain ABI (32-bit enums / structs).
constexpr uint32_t kVkColorSpaceSrgbNonlinear       = 0;
constexpr uint32_t kVkColorSpaceExtendedSrgbLinear  = 1000104002;
constexpr uint32_t kVkColorSpaceHdr10St2084         = 1000104008;
constexpr uint32_t kVkStructureTypeHdrMetadataExt   = 1000105000;

struct VkXYColorEXT_Local {
    float x;
    float y;
};

struct VkHdrMetadataEXT_Local {
    uint32_t           sType;
    const void*        pNext;
    VkXYColorEXT_Local displayPrimaryRed;
    VkXYColorEXT_Local displayPrimaryGreen;
    VkXYColorEXT_Local displayPrimaryBlue;
    VkXYColorEXT_Local whitePoint;
    float              maxLuminance;
    float              minLuminance;
    float              maxContentLightLevel;
    float              maxFrameAverageLightLevel;
};

struct D3D9VkExtOutputMetadata_Local {
    float RedPrimary[2];
    float GreenPrimary[2];
    float BluePrimary[2];
    float WhitePoint[2];
    float MinLuminance;
    float MaxLuminance;
    float MaxFullFrameLuminance;
};

// DXVK ID3D9VkExtSwapchain ({13776e93-4aa9-430a-a4ec-fe9e281181d5})
struct __declspec(uuid("13776e93-4aa9-430a-a4ec-fe9e281181d5")) ID3D9VkExtSwapchain : IUnknown {
    virtual BOOL    STDMETHODCALLTYPE CheckColorSpaceSupport(uint32_t ColorSpace) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetColorSpace(uint32_t ColorSpace) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetHDRMetaData(const VkHdrMetadataEXT_Local* pHDRMetadata) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentOutputDesc(D3D9VkExtOutputMetadata_Local* pOutputDesc) = 0;
    virtual void    STDMETHODCALLTYPE UnlockAdditionalFormats() = 0;
};

using CreateDXGIFactory1_t = HRESULT(WINAPI*)(REFIID, void**);
using DrawQuad_t           = void(__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                                            uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

CreateDXGIFactory1_t   g_createDxgiFactory1;
bool                   g_dxgiTried;

IDirect3DDevice9*      g_device;
std::atomic<HWND>      g_hwnd;
bool                   g_isDxvk;
D3DFORMAT              g_bbFormat = D3DFMT_A8R8G8B8;

IDirect3DPixelShader9* g_tonemapPS;
IDirect3DDevice9*      g_shaderDev;

// Active HDR state (updated on device ready, after display changes and on runtime toggle in EndDrawingViewport).
bool                   g_hdrActive;
uint32_t               g_activeColorSpace = kVkColorSpaceSrgbNonlinear;
float                  g_activePaperWhite = 200.0f;
float                  g_activePeak       = 400.0f;
float                  g_activePeakRatio  = 2.0f;
float                  g_displayPeakNits  = 0.0f;
float                  g_displayMinNits   = 0.001f;
bool                   g_winHdrOn;
HMONITOR               g_lastMonitor;

// Last user settings snapshot for instant runtime-toggle detection without DXGI polling.
bool                   g_seenEnabled      = true;
float                  g_seenPaperWhite   = -1.0f;
float                  g_seenPeak         = -1.0f;
int                    g_seenOutputMode   = -1;

// One-time verification of SceneColorLDR (DefaultColorUI) RT0 format per device.
bool                   g_checkedLdrRt;
bool                   g_ldrIs8Bit;

struct MonitorHdrInfo {
    bool  winHdrOn  = false;
    float maxNits   = 0.0f;
    float minNits   = 0.001f;
    float maxFull   = 0.0f;
    float sdrWhite  = 0.0f;                  // "SDR content brightness" in Windows, nits
    float red[2]    = { 0.64f, 0.33f };
    float green[2]  = { 0.30f, 0.60f };
    float blue[2]   = { 0.15f, 0.06f };
    float white[2]  = { 0.3127f, 0.3290f };
};

MonitorHdrInfo g_monInfo;

float WindowsWhite(HMONITOR mon) try {
    MONITORINFOEXW mi{}; mi.cbSize = sizeof mi; UINT32 np = 0, nm = 0;
    if (!GetMonitorInfoW(mon, &mi) || GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm)) return 0;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np); std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr)) return 0;
    for (UINT32 i = 0; i < np; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME name{}; name.header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof name, paths[i].sourceInfo.adapterId, paths[i].sourceInfo.id };
        if (DisplayConfigGetDeviceInfo(&name.header) || wcscmp(name.viewGdiDeviceName, mi.szDevice)) continue;
        DISPLAYCONFIG_SDR_WHITE_LEVEL white{}; white.header = { DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL, sizeof white, paths[i].targetInfo.adapterId, paths[i].targetInfo.id };
        if (!DisplayConfigGetDeviceInfo(&white.header)) return white.SDRWhiteLevel * 80.0f / 1000.0f;
    }
    return 0;
} catch (const std::exception&) {
    static ub::MemoryWarning low; low("HDR white level"); return 0;
}

bool QueryMonitorHdr(HWND hwnd, MonitorHdrInfo& out, HMONITOR& outMon) {
    out = MonitorHdrInfo{};
    outMon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);

    if (!g_dxgiTried) {
        g_dxgiTried = true;
        HMODULE dxgi = GetModuleHandleA("dxgi.dll");
        if (!dxgi) dxgi = LoadLibraryA("dxgi.dll");
        if (dxgi) g_createDxgiFactory1 = (CreateDXGIFactory1_t)GetProcAddress(dxgi, "CreateDXGIFactory1");
    }
    if (!g_createDxgiFactory1) return false;

    IDXGIFactory1* fac = nullptr;
    if (FAILED(g_createDxgiFactory1(__uuidof(IDXGIFactory1), (void**)&fac)) || !fac)
        return false;

    bool found = false;
    for (UINT ai = 0; !found; ++ai) {
        IDXGIAdapter1* adp = nullptr;
        if (fac->EnumAdapters1(ai, &adp) == DXGI_ERROR_NOT_FOUND) break;
        if (!adp) break;
        for (UINT oi = 0; !found; ++oi) {
            IDXGIOutput* o = nullptr;
            if (adp->EnumOutputs(oi, &o) == DXGI_ERROR_NOT_FOUND) break;
            if (!o) break;
            IDXGIOutput6* o6 = nullptr;
            if (SUCCEEDED(o->QueryInterface(__uuidof(IDXGIOutput6), (void**)&o6)) && o6) {
                DXGI_OUTPUT_DESC1 d1{};
                if (SUCCEEDED(o6->GetDesc1(&d1)) && d1.Monitor == outMon) {
                    out.winHdrOn = (d1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
                    out.maxNits  = d1.MaxLuminance;
                    out.minNits  = d1.MinLuminance > 0.0f ? d1.MinLuminance : 0.001f;
                    out.maxFull  = d1.MaxFullFrameLuminance;
                    if (d1.RedPrimary[0] > 0.0f && d1.WhitePoint[0] > 0.0f) {
                        out.red[0]   = d1.RedPrimary[0];   out.red[1]   = d1.RedPrimary[1];
                        out.green[0] = d1.GreenPrimary[0]; out.green[1] = d1.GreenPrimary[1];
                        out.blue[0]  = d1.BluePrimary[0];  out.blue[1]  = d1.BluePrimary[1];
                        out.white[0] = d1.WhitePoint[0];   out.white[1] = d1.WhitePoint[1];
                    }
                    found = true;
                }
                o6->Release();
            }
            o->Release();
        }
        adp->Release();
    }
    fac->Release();
    if (found) out.sdrWhite = WindowsWhite(outMon);
    return found;
}

// Asking Windows takes milliseconds and the answer hardly ever changes. A thread of its own asks again only when Windows says that a display
// changed (HDR switched, another monitor) or when the game comes back to the front, because the brightness slider is outside the game. In between it
// sleeps. The render thread only looks at the count of changes.
SRWLOCK g_askLock = SRWLOCK_INIT; MonitorHdrInfo g_askedInfo; HMONITOR g_askedMonitor; volatile LONG g_asked; LONG g_askedSeen;
constexpr UINT_PTR kAsk = 1;                                  // timer: a change comes with several messages, and Windows needs a moment to settle
bool Differs(const MonitorHdrInfo& a, const MonitorHdrInfo& b) { return a.winHdrOn != b.winHdrOn || std::fabs(a.maxNits - b.maxNits) > 1 || std::fabs(a.sdrWhite - b.sdrWhite) > 1; }
void AskAgain() {
    const LONG generation = InterlockedCompareExchange(&g_asked, 0, 0);
    HWND w = g_hwnd; MonitorHdrInfo now; HMONITOR mon = nullptr;
    if (!w || !IsWindow(w) || !QueryMonitorHdr(w, now, mon)) return;
    AcquireSRWLockExclusive(&g_askLock);
    // A reset that finished while Windows was answering already published newer data.
    if (generation == g_asked && w == g_hwnd && (mon != g_askedMonitor || Differs(now, g_askedInfo))) {
        g_askedInfo = now; g_askedMonitor = mon;
        InterlockedIncrement(&g_asked);
    }
    ReleaseSRWLockExclusive(&g_askLock);
}
HWND g_listener;
LRESULT CALLBACK Listen(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_DISPLAYCHANGE || m == WM_SETTINGCHANGE) SetTimer(w, kAsk, 500, nullptr);
    if (m == WM_TIMER && a == kAsk) { KillTimer(w, kAsk); AskAgain(); return 0; }
    return DefWindowProcA(w, m, a, b);
}
void CALLBACK Front(HWINEVENTHOOK, DWORD event, HWND w, LONG object, LONG child, DWORD, DWORD) {
    if (event == EVENT_OBJECT_LOCATIONCHANGE && (object != OBJID_WINDOW || child != CHILDID_SELF)) return;
    if (w && w == g_hwnd) SetTimer(g_listener, kAsk, 200, nullptr);
}
DWORD WINAPI AskWindows(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    WNDCLASSA c{}; c.lpfnWndProc = Listen; c.hInstance = ub::Self(); c.lpszClassName = "UnboundDisplayListener"; RegisterClassA(&c);
    g_listener = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, c.lpszClassName, "", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, c.hInstance, nullptr);   // never shown
    if (!g_listener) return 0;
    SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, Front, 0, 0, WINEVENT_OUTOFCONTEXT);
    if (!SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, Front,
                         GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT))
        Log("HDR: cannot track window moves, error %lu", GetLastError());
    MSG m; while (GetMessageA(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageA(&m); }
    return 0;
}

void LogOutputStatus(const char* why) {
    int st = PrecisionGetDxvkOutputStatus();
    if (!st) return;
    int bits = st & 0x7F;
    bool isFloat = (st & 0x80) != 0;
    int cs = (st >> 8) & 0xF;
    int pm = (st >> 12) & 0xF;
    int imgs = (st >> 16) & 0xF;
    bool flipNoFse = ((st >> 20) & 1) != 0;
    bool extSrgb = ((st >> 21) & 1) != 0;
    bool ditherOn = ((st >> 22) & 1) != 0;

    static const char* kCsNames[] = { "unknown", "sRGB", "scRGB-linear", "HDR10-PQ" };
    static const char* kPmNames[] = { "unknown", "IMMEDIATE", "MAILBOX", "FIFO", "FIFO_RELAXED" };
    ub::Log("hdr (%s): swapchain %d-bit %s, space %s, present %s, %d images, flip %s, extSrgb %s, dither %s",
            why, bits, isFloat ? "float" : "unorm",
            kCsNames[cs < 4 ? cs : 0], kPmNames[pm < 5 ? pm : 0],
            imgs, flipNoFse ? "on" : "FSE", extSrgb ? "on" : "off", ditherOn ? "on" : "off");
}

void ApplyHdrState(bool queryDisplay) {
    g_seenEnabled    = g_hdrEnabled;
    g_seenPaperWhite = g_hdrPaperWhite;
    g_seenPeak       = g_hdrPeak;
    g_seenOutputMode = g_hdrOutputMode;

    if (queryDisplay) {
        HMONITOR mon = nullptr;
        g_monInfo = {};
        if (g_hwnd) QueryMonitorHdr(g_hwnd, g_monInfo, mon);
        AcquireSRWLockExclusive(&g_askLock);
        g_askedInfo = g_monInfo; g_askedMonitor = mon;
        g_askedSeen = InterlockedIncrement(&g_asked);
        ReleaseSRWLockExclusive(&g_askLock);
        g_lastMonitor     = mon;
        g_winHdrOn        = g_monInfo.winHdrOn;
        g_displayPeakNits = g_monInfo.maxNits;
        g_displayMinNits  = g_monInfo.minNits;
    }

    bool canHdr = g_hdrEnabled
               && g_isDxvk
               && g_device != nullptr
               && g_bbFormat == D3DFMT_A16B16G16R16F
               && PrecisionHasDxvkOutput()
               && g_winHdrOn;

    IDirect3DSwapChain9* sc = nullptr;
    ID3D9VkExtSwapchain* ext = nullptr;
    if (g_device && g_isDxvk && SUCCEEDED(g_device->GetSwapChain(0, &sc)) && sc) {
        sc->QueryInterface(__uuidof(ID3D9VkExtSwapchain), (void**)&ext);
        sc->Release();
    }

    if (canHdr && ext) {
        // Fallback to DXVK's EDID peak query if DXGI reported 0.
        if (g_displayPeakNits <= 0.0f) {
            D3D9VkExtOutputMetadata_Local om{};
            if (SUCCEEDED(ext->GetCurrentOutputDesc(&om)) && om.MaxLuminance > 0.0f) {
                g_displayPeakNits = om.MaxLuminance;
                if (om.MinLuminance > 0.0f) g_displayMinNits = om.MinLuminance;
            }
        }

        uint32_t wantCs = 0;
        if (g_hdrOutputMode == 1) {
            if (ext->CheckColorSpaceSupport(kVkColorSpaceExtendedSrgbLinear))
                wantCs = kVkColorSpaceExtendedSrgbLinear;
            else if (ext->CheckColorSpaceSupport(kVkColorSpaceHdr10St2084))
                wantCs = kVkColorSpaceHdr10St2084;
        } else if (g_hdrOutputMode == 2) {
            if (ext->CheckColorSpaceSupport(kVkColorSpaceHdr10St2084))
                wantCs = kVkColorSpaceHdr10St2084;
            else if (ext->CheckColorSpaceSupport(kVkColorSpaceExtendedSrgbLinear))
                wantCs = kVkColorSpaceExtendedSrgbLinear;
        } else {
            // Auto: prefer scRGB (FP16, exact primaries, zero quantization), fallback to HDR10 PQ.
            if (ext->CheckColorSpaceSupport(kVkColorSpaceExtendedSrgbLinear))
                wantCs = kVkColorSpaceExtendedSrgbLinear;
            else if (ext->CheckColorSpaceSupport(kVkColorSpaceHdr10St2084))
                wantCs = kVkColorSpaceHdr10St2084;
        }

        if (wantCs != 0) {
            float pw   = std::clamp(g_hdrPaperWhite > 0 ? g_hdrPaperWhite : g_monInfo.sdrWhite > 0 ? g_monInfo.sdrWhite : 200.0f, 80.0f, 500.0f);
            float peak = hdr_math::EffectivePeak(g_hdrPeak, g_displayPeakNits, pw);

            bool csChanged = (wantCs != g_activeColorSpace);
            bool paramsChanged = (!g_hdrActive || pw != g_activePaperWhite || peak != g_activePeak);

            HRESULT hrCs = csChanged ? ext->SetColorSpace(wantCs) : S_OK;
            if (SUCCEEDED(hrCs)) {
                VkHdrMetadataEXT_Local meta{};
                meta.sType                     = kVkStructureTypeHdrMetadataExt;
                meta.displayPrimaryRed         = { g_monInfo.red[0],   g_monInfo.red[1] };
                meta.displayPrimaryGreen       = { g_monInfo.green[0], g_monInfo.green[1] };
                meta.displayPrimaryBlue        = { g_monInfo.blue[0],  g_monInfo.blue[1] };
                meta.whitePoint                = { g_monInfo.white[0], g_monInfo.white[1] };
                meta.maxLuminance              = peak;
                meta.minLuminance              = g_displayMinNits;
                meta.maxContentLightLevel      = peak;
                meta.maxFrameAverageLightLevel = std::min(peak, std::max(pw, g_monInfo.maxFull));
                if (csChanged || paramsChanged)
                    ext->SetHDRMetaData(&meta);

                g_hdrActive        = true;
                g_activeColorSpace = wantCs;
                g_activePaperWhite = pw;
                g_activePeak       = peak;
                g_activePeakRatio  = peak / pw;
                PrecisionPushDxvkOutput(pw, 1);

                if (csChanged || paramsChanged) {
                    ub::Log("hdr: ON (%s), paperWhite=%.0f nits, peak=%.0f nits (display=%.0f), ratio=%.2f",
                            wantCs == kVkColorSpaceExtendedSrgbLinear ? "scRGB" : "HDR10",
                            pw, peak, g_displayPeakNits, g_activePeakRatio);
                    LogOutputStatus("hdr-on");
                }
                ext->Release();
                return;
            }
            ub::Log("hdr: SetColorSpace(%u) failed (%08lX), staying in SDR", wantCs, hrCs);
        } else {
            ub::Log("hdr: swapchain reports no scRGB/HDR10 support, staying in SDR");
        }
    }

    bool wasActive = g_hdrActive || (g_activeColorSpace != kVkColorSpaceSrgbNonlinear);
    g_hdrActive = false;
    if (ext && g_activeColorSpace != kVkColorSpaceSrgbNonlinear) {
        ext->SetColorSpace(kVkColorSpaceSrgbNonlinear);
        g_activeColorSpace = kVkColorSpaceSrgbNonlinear;
    }
    if (ext) ext->Release();

    PrecisionPushDxvkOutput(0.0f, 0);
    if (wasActive || queryDisplay) {
        ub::Log("hdr: OFF (user=%s, dxvk=%s, bb=%d, winHdr=%s)",
                g_hdrEnabled ? "auto" : "off", g_isDxvk ? "yes" : "no",
                (int)g_bbFormat, g_winHdrOn ? "on" : "off");
        LogOutputStatus("sdr");
    }
}

void ReleaseShader() {
    if (g_tonemapPS) { g_tonemapPS->Release(); g_tonemapPS = nullptr; }
    g_shaderDev    = nullptr;
    g_checkedLdrRt = false;
    g_ldrIs8Bit    = false;
}

void DrawToneMapCommon(DrawQuad_t orig, bool isBackBuffer,
                       uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5,
                       uint32_t a6, uint32_t a7, uint32_t a8, uint32_t a9, uint32_t a10, uint32_t a11) {
    IDirect3DDevice9* dev = ub::Global<IDirect3DDevice9*>(0x2079CCC);

    // One-time verification of SceneColorLDR (DefaultColorUI) surface format per device.
    if (!isBackBuffer && !g_checkedLdrRt && dev) {
        g_checkedLdrRt = true;
        IDirect3DSurface9* rt = nullptr;
        if (SUCCEEDED(dev->GetRenderTarget(0, &rt)) && rt) {
            D3DSURFACE_DESC desc{};
            if (SUCCEEDED(rt->GetDesc(&desc))) {
                g_ldrIs8Bit = (desc.Format == D3DFMT_A8R8G8B8 || desc.Format == D3DFMT_X8R8G8B8);
                ub::Log("hdr: SceneColorLDR RT0 format %d (%ux%u, %s)",
                        (int)desc.Format, desc.Width, desc.Height,
                        desc.Format == D3DFMT_A16B16G16R16F ? "FP16" : g_ldrIs8Bit ? "8-bit" : "other");
            }
            rt->Release();
        }
    }

    float nativeDither = (isBackBuffer || g_ldrIs8Bit) ? PrecisionNativeDitherStep8() : 0.0f;
    bool wantHdr    = g_hdrActive;
    bool wantDither = !wantHdr && nativeDither > 0.0f;

    // Off = zero cost and 100% stock shader.
    if ((!wantHdr && !wantDither && !g_trueBlack) || !dev || ub::Global<int>(0x1FFA330) != 0) {
        orig(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
        return;
    }

    if (g_shaderDev != dev) {
        if (g_tonemapPS) { g_tonemapPS->Release(); g_tonemapPS = nullptr; }
        g_shaderDev = dev;
    }
    if (!g_tonemapPS)
        dev->CreatePixelShader((const DWORD*)g_sh_tonemap_hdr, &g_tonemapPS);
    if (!g_tonemapPS) {
        orig(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
        return;
    }

    IDirect3DPixelShader9* prevPS = nullptr;
    float prevC16[4] = {};
    dev->GetPixelShader(&prevPS);
    dev->GetPixelShaderConstantF(16, prevC16, 1);

    float params[4] = {
        wantHdr ? 1.0f : 0.0f,
        wantHdr ? g_activePeakRatio : 1.0f,
        wantDither ? nativeDither : 0.0f,
        g_trueBlack ? 1.0f : 0.0f,
    };
    dev->SetPixelShader(g_tonemapPS);
    dev->SetPixelShaderConstantF(16, params, 1);
    orig(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);

    dev->SetPixelShaderConstantF(16, prevC16, 1);
    dev->SetPixelShader(prevPS);
    if (prevPS) prevPS->Release();
}

void __cdecl DrawToneMapBackBuffer(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5,
                                   uint32_t a6, uint32_t a7, uint32_t a8, uint32_t a9, uint32_t a10, uint32_t a11) {
    DrawToneMapCommon((DrawQuad_t)0x12CE8E0, true, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
}

void __cdecl DrawToneMapLdr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5,
                            uint32_t a6, uint32_t a7, uint32_t a8, uint32_t a9, uint32_t a10, uint32_t a11) {
    DrawToneMapCommon((DrawQuad_t)0x10C5B30, false, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
}

// Same scale as the DXVK output pass. Only read on the render thread.
float PhotoWhite() { return g_hdrActive ? g_activePaperWhite : 0; }
bool Early() {
    char mode[16];
    ub::CfgStr("Graphics", "HDR", "auto", mode, sizeof mode);
    auto selection = hdr_math::ParseMode(mode);
    g_hdrEnabled    = selection.hdr;
    g_trueBlack     = selection.trueBlack;
    g_hdrPaperWhite = std::clamp(ub::CfgFloat("Graphics", "PaperWhite", 0.0f), 0.0f, 500.0f);
    g_hdrPeak       = std::max(ub::CfgFloat("Graphics", "Peak", 0.0f), 0.0f);

    char outMode[16];
    ub::CfgStr("Graphics", "HDROutput", "auto", outMode, sizeof outMode);
    if (!_stricmp(outMode, "scrgb"))      g_hdrOutputMode = 1;
    else if (!_stricmp(outMode, "hdr10")) g_hdrOutputMode = 2;
    else                                  g_hdrOutputMode = 0;

    bool ok = true;
    ok &= ub::PatchCall(0x12D7EC0, 0x12CE8E0, (void*)DrawToneMapBackBuffer, "TdToneMapping BackBuffer HDR/dither");
    ok &= ub::PatchCall(0x12D7F95, 0x10C5B30, (void*)DrawToneMapLdr,        "TdToneMapping SceneColorLDR HDR");
    if (ok) ub::Offer("PhotoWhite", (void*)PhotoWhite);
    return ok;
}

} // namespace

bool HdrWantsFloatBackBuffer() { return g_hdrEnabled; }

void OnHdrDeviceLost() {
    ReleaseShader();
    g_hdrActive        = false;
    g_activeColorSpace = kVkColorSpaceSrgbNonlinear;
}

void OnHdrDeviceReady(IDirect3DDevice9* dev, HWND hwnd, bool isDxvk, D3DFORMAT bbFmt) {
    ReleaseShader();
    g_device           = dev;
    g_hwnd             = hwnd;
    g_isDxvk           = isDxvk;
    g_bbFormat         = bbFmt;
    g_hdrActive        = false;
    g_activeColorSpace = kVkColorSpaceSrgbNonlinear;
    ApplyHdrState(true);
    static bool asking;
    if (!asking && hwnd && isDxvk && g_hdrEnabled) {
        if (HANDLE t = CreateThread(nullptr, 0, AskWindows, nullptr, 0, nullptr)) { asking = true; CloseHandle(t); }
    }
}

// Render thread, called right before IDirect3DDevice9::Present.
// Takes over changed settings, and what AskWindows() found out about the monitor.
void OnHdrBeforePresent() {
    if (!g_device) return;
    bool settingsChanged = (g_hdrEnabled    != g_seenEnabled)
                        || (g_hdrPaperWhite != g_seenPaperWhite)
                        || (g_hdrPeak       != g_seenPeak)
                        || (g_hdrOutputMode != g_seenOutputMode);
    LONG asked = InterlockedCompareExchange(&g_asked, 0, 0);
    if (!settingsChanged && asked == g_askedSeen) return;
    if (asked != g_askedSeen) {
        AcquireSRWLockShared(&g_askLock); g_askedSeen = g_asked; g_monInfo = g_askedInfo; g_lastMonitor = g_askedMonitor; ReleaseSRWLockShared(&g_askLock);
        g_winHdrOn = g_monInfo.winHdrOn; g_displayPeakNits = g_monInfo.maxNits; g_displayMinNits = g_monInfo.minNits;
    }
    ApplyHdrState(false);
}

} // namespace ub

UB_MODULE(hdr, "HDR", ub::Early, nullptr, nullptr, nullptr);

#endif // UB_HDR_TEST_ONLY
