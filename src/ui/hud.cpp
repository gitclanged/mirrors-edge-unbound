// Resolution- and aspect-ratio-independent HUD and UI scaling (720p to 8K; 16:9, 21:9, 32:9, 16:10, 4:3).
//
// Reference: 1280x720 and 1920x1080 in 16:9. Every formula is an identity at 1280x720 so nothing changes there.
// See docs/dev/UI.md for the full audit of HUD scripts, native UI scaling, texture filtering, and low-res art inventory.
#include "../core/script.h"
#include "subtitles.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <cstring>
#include <iterator>

namespace {

// ---- Pure scaling helpers (tested offline in tests/hud_test.cpp)

constexpr float kRefW = 1280.0f;
constexpr float kRefH = 720.0f;
constexpr float kAspect16x9 = 16.0f / 9.0f;
constexpr float kInvAspect16x9 = 9.0f / 16.0f;

// Effective 16:9 design height inside a WxH viewport:
//   16:9        -> H
//   >16:9 (21:9, 32:9) -> H (pillarboxed 16:9 safe box)
//   <16:9 (16:10, 4:3) -> W * 9/16 (letterboxed 16:9 safe box, matching UISafeRegionPanel bForce16x9)
inline float Effective16x9Height(float w, float h) {
    if (!(w > 0.0f) || !(h > 0.0f)) return kRefH;
    float h16x9 = w * kInvAspect16x9;
    return h16x9 < h ? h16x9 : h;
}

inline float HudScale(float h) {
    return (h > 0.0f) ? (h / kRefH) : 1.0f;
}

inline float UiScale(float w, float h) {
    return Effective16x9Height(w, h) / kRefH;
}

// Clamped width such that Clamped16x9Width(w, h) * (9/16) == Effective16x9Height(w, h).
inline float Clamped16x9Width(float w, float h) {
    if (!(w > 0.0f) || !(h > 0.0f)) return w;
    float maxW = h * kAspect16x9;
    return w > maxW ? maxW : w;
}

// Clamp HeightTest passed to MultiFont so ultrawide callers using W * (9/16) never exceed viewport height.
inline float ClampFontHeight(float heightTest, float vpH) {
    if (vpH > 0.0f && heightTest > vpH) return vpH;
    return heightTest;
}

struct Vec2 { float x, y; };
struct IntRect { int minX, minY, maxX, maxY; };

// UI-01: TdHUD.ComputeHUDPosition.
// On 16:9 and narrower (<16:9), identical to stock (PosX * ClipX/1280, PosY * ClipY/720).
// On wide screens (>16:9, e.g. 21:9 and 32:9), corner-anchored elements stay at their corner with height-proportional
// margins, while center-zone elements stay centered around ClipX * 0.5.
inline Vec2 ComputeCornerAnchoredHUDPos(float posX, float posY, float width, float height, float clipX, float clipY) {
    float rsX = clipX / kRefW;
    float rsY = clipY / kRefH;
    float absX = std::fabs(posX);
    float absY = std::fabs(posY);
    float baseX;
    if (clipX > clipY * kAspect16x9 + 0.5f) {
        if (absX < 512.0f) {
            baseX = absX * rsY;
        } else if (absX > 768.0f) {
            baseX = clipX - (kRefW - absX) * rsY;
        } else {
            baseX = clipX * 0.5f + (absX - kRefW * 0.5f) * rsY;
        }
    } else {
        baseX = absX * rsX;
    }
    float outX = (posX < 0.0f) ? (baseX - width) : baseX;
    float baseY = absY * rsY;
    float outY = (posY < 0.0f) ? (baseY - height) : baseY;
    return { outX, outY };
}

// UI-02: TdSPHUD.DrawLivingHUD crosshairs (drawn centered at raw texel size in stock).
struct RectF { float x, y, w, h; };
inline RectF ScaleCrosshairRect(float x, float y, float w, float h, float scale) {
    float cx = x + 0.5f * w;
    float cy = y + 0.5f * h;
    float nw = w * scale;
    float nh = h * scale;
    return { cx - 0.5f * nw, cy - 0.5f * nh, nw, nh };
}

// UI-03: TdSPHUD.DrawPopUp icon aspect fix and cursor spacing fix.
inline Vec2 ScalePopupIconSize(float xl, float yl, float rsx, float rsy) {
    if (!(rsx > 0.0f) || !(rsy > 0.0f)) return { xl, yl };
    return { xl * (rsy / rsx), yl };
}

inline float PopupTextShiftX(bool hasIcon, float iconTexW, bool hasButton, bool isMessageFont, float rsx, float rsy) {
    float diff = rsx - rsy;
    if (diff == 0.0f) return 0.0f;
    float shift = 0.0f;
    if (hasIcon) shift += (iconTexW + 32.0f) * diff;
    if (isMessageFont && hasButton) shift += 16.0f * diff;
    return shift;
}

// UI-04: TdTimeTrialHUD.DrawTrackProgress fixed-pixel pieces (4px X offset, 20px width, 8px top, 16px mid inset, 10px bottom).
enum class BarPiece { None, Top, Middle, Bottom };
struct TileGeom { float x, y, xl, yl, vl; bool skip; };
inline TileGeom ScaleTimeTrialBarPiece(BarPiece piece, float x, float y, float xl, float yl, float vl, float scale) {
    if (piece == BarPiece::None || scale == 1.0f || !(scale > 0.0f)) return { x, y, xl, yl, vl, false };
    float nx = (x + 4.0f) - 4.0f * scale;
    float nxl = xl * scale;
    if (piece == BarPiece::Top) {
        return { nx, y, nxl, yl * scale, vl, false };
    }
    if (piece == BarPiece::Middle) {
        float segH = yl + 16.0f;
        float midH = segH - 16.0f * scale;
        if (midH <= 0.0f) return { nx, y, nxl, 0.0f, 0.0f, true };
        float ny = (y - 8.0f) + 8.0f * scale;
        return { nx, ny, nxl, midH, midH / scale, false };
    }
    // Bottom
    float ny = (y + 8.0f) - 8.0f * scale;
    return { nx, ny, nxl, yl * scale, vl, false };
}

// UI-05: TdTimeTrialHUD.DrawSpeed unit offset excess (42 * RSX vs 42 * EffectiveScale).
inline float SpeedUnitExcessX(float clipX, float clipY) {
    if (!(clipX > 0.0f) || !(clipY > 0.0f)) return 0.0f;
    float rsx = clipX / kRefW;
    float eff = Effective16x9Height(clipX, clipY) / kRefH;
    return 42.0f * (rsx - eff);
}

// UI-06: TdUIRaceProgressBar::Render_Widget fixed-pixel bar pieces (20px width, 8px top, 20px mid inset, 12px/16px bottom).
inline TileGeom ScaleUiRaceBarPiece(BarPiece piece, float x, float y, float xl, float yl, float scale) {
    if (piece == BarPiece::None || scale == 1.0f || !(scale > 0.0f)) return { x, y, xl, yl, 1.0f, false };
    float nxl = xl * scale;
    if (piece == BarPiece::Top) {
        return { x, y, nxl, yl * scale, 1.0f, false };
    }
    if (piece == BarPiece::Middle) {
        float segH = yl + 20.0f;
        float midH = segH - 20.0f * scale;
        if (midH <= 0.0f) return { x, y, nxl, 0.0f, 1.0f, true };
        float ny = (y - 8.0f) + 8.0f * scale;
        return { x, ny, nxl, midH, 1.0f, false };
    }
    // Bottom
    float ny = (y + 12.0f) - 12.0f * scale;
    return { x, ny, nxl, yl * scale, 1.0f, false };
}

inline float UiRaceBarHorizTextShiftY(int sectionIdx, float scale) {
    if (scale == 1.0f) return 0.0f;
    return ((sectionIdx & 1) == 0) ? (-2.0f * (scale - 1.0f)) : (14.0f * (scale - 1.0f));
}

// UI-08: Subtitle safe region & outline scaling.
// Fixes the unsigned underflow `(UINT)(SizeY - (UINT)(SizeX * 9/16)) >> 1` that pushed subtitles off-screen on >16:9.
inline IntRect ComputeSubtitleRect(float vpW, float vpH, float minX, float minY, float maxX, float maxY) {
    float h16 = Effective16x9Height(vpW, vpH);
    float w16 = h16 * kAspect16x9;
    if (w16 > vpW) w16 = vpW;
    float xPad = (vpW - w16) * 0.5f;
    float yPad = (vpH - h16) * 0.5f;
    return {
        (int)(xPad + minX * w16),
        (int)(yPad + minY * h16),
        (int)(xPad + maxX * w16),
        (int)(yPad + maxY * h16)
    };
}

inline IntRect TrimSubtitleRect(float vpW, float vpH, IntRect r) {
    float h16 = Effective16x9Height(vpW, vpH);
    float w16 = h16 * kAspect16x9;
    if (w16 > vpW) w16 = vpW;
    float xPad = (vpW - w16) * 0.5f;
    float yPad = (vpH - h16) * 0.5f;
    int safeMinX = (int)(xPad + w16 * 0.1f);
    int safeMaxX = (int)(xPad + w16 * 0.9f);
    int safeMaxY = (int)(yPad + h16 * 0.9f);
    if (r.minX < safeMinX || r.maxX > safeMaxX) {
        int dL = safeMinX - r.minX;
        int dR = r.maxX - safeMaxX;
        int d = dL > dR ? dL : dR;
        r.minX += d;
        r.maxX -= d;
    }
    if (r.maxY > safeMaxY) r.maxY = safeMaxY;
    return r;
}

inline Vec2 SubtitleOutlineDelta(int callIdx, float scale) {
    float d = scale - 1.0f;
    if (d <= 0.0f) return { 0.0f, 0.0f };
    switch (callIdx % 5) {
        case 0: return { -d, -d }; // stock (-1, -1) -> (-scale, -scale)
        case 1: return { -d,  d }; // stock (-1, +1) -> (-scale, +scale)
        case 2: return {  d,  d }; // stock (+1, +1) -> (+scale, +scale)
        case 3: return {  d, -d }; // stock (+1, -1) -> (+scale, -scale)
        default: return { 0.0f, 0.0f };
    }
}

// UI-09: Scale fixed-pixel UI dock padding authored at 1280x720.
inline float ScaleDockPaddingPixels(float rawPx, float vpW, float vpH) {
    return rawPx * UiScale(vpW, vpH);
}

// UI-12: Keep TdHudHitIndicator square (default Position is 0.125x0.16666 of scene = square at 4:3, stretched on wider screens).
inline void SquareHitIndicatorBounds(float bounds[4]) {
    float w = bounds[2] - bounds[0];
    float h = bounds[3] - bounds[1];
    if (h > 0.0f && std::fabs(w - h) > 0.5f) {
        float cx = 0.5f * (bounds[0] + bounds[2]);
        bounds[0] = cx - 0.5f * h;
        bounds[2] = cx + 0.5f * h;
    }
}

// ---- Engine memory helpers (verified against MirrorsEdge.exe 1.0.1.0)

constexpr uintptr_t kGEngine = 0x1FF8B20;

using GetUInt_t = uint32_t(__fastcall*)(void*, void*);

bool GetViewportSize(float& outW, float& outH) {
    void* eng = ub::Global<void*>(kGEngine);
    if (!eng) return false;
    void* gvc = ub::At<void*>(eng, 0x2C8);
    if (!gvc) return false;
    void* vp = ub::At<void*>(gvc, 0x44);
    if (!vp) return false;
    uint32_t w = ((GetUInt_t)ub::VT(vp, 0x08))(vp, nullptr);
    uint32_t h = ((GetUInt_t)ub::VT(vp, 0x0C))(vp, nullptr);
    if (w == 0 || h == 0) return false;
    outW = (float)w;
    outH = (float)h;
    return true;
}

bool GetRenderTargetSize(void* fcanvas, float& outW, float& outH) {
    if (!fcanvas) return GetViewportSize(outW, outH);
    void* rt = ub::At<void*>(fcanvas, 0x04);
    if (!rt) return GetViewportSize(outW, outH);
    uint32_t w = ((GetUInt_t)ub::VT(rt, 0x08))(rt, nullptr);
    uint32_t h = ((GetUInt_t)ub::VT(rt, 0x0C))(rt, nullptr);
    if (w == 0 || h == 0) return GetViewportSize(outW, outH);
    outW = (float)w;
    outH = (float)h;
    return true;
}

// ---- UE3 out-parameter reflection (matches src/rate/look.cpp)
// FFrame::OutParms = +0x18, UProperty::PropertyFlags = +0x4C, UProperty::Offset = +0x64.
struct OutParmRec { void* prop; uint8_t* addr; OutParmRec* next; };
struct OutParmInfo { void* prop = nullptr; int offset = -1; int count = 0; };

OutParmInfo FindOutParm(void* fn, const char* name) {
    OutParmInfo info;
    if (!fn) return info;
    info.offset = ub::FieldOffset(fn, name);
    if (info.offset < 0) return info;
    for (void* c = ub::At<void*>(fn, 0x4C); c; c = ub::At<void*>(c, 0x40)) {
        uint32_t flags = ub::At<uint32_t>(c, 0x4C);
        if ((flags & 0x480u) == 0x80u && (flags & 0x100u) != 0) {
            ++info.count;
            if (ub::At<int>(c, 0x64) == info.offset) info.prop = c;
        }
    }
    return info;
}

template <class T>
T* OutParmPtr(ub::Frame& f, const OutParmInfo& info) {
    auto* rec = ub::At<OutParmRec*>(&f, 0x18);
    for (int i = 0; i < info.count && rec; ++i) {
        if (rec->prop == info.prop) return (T*)rec->addr;
        if (i + 1 < info.count) rec = rec->next;
    }
    return (T*)(f.locals + info.offset);
}

// ---- Resolved script offsets (populated once at EngineReady)

int g_offHudCanvas = -1;
int g_offHudTinyFont = -1;
int g_offSpUnarmedCH = -1, g_offSpReactionCH = -1, g_offSpWeaponCH = -1;
int g_offTtTopBar = -1, g_offTtMidBar = -1, g_offTtBotBar = -1;

struct FnComputeHudPos {
    int posX = -1, posY = -1, width = -1, height = -1;
    OutParmInfo outFinalPos;
} g_fnCompute;

int g_offDrawTextOutX = -1;

// ---- Scoped HUD draw state (game thread only, zero allocations)

enum class DrawScope { None, Crosshair, PopUp, TimeTrial };

struct HudScopeState {
    DrawScope mode = DrawScope::None;
    void* hud = nullptr;
    bool popupHasIcon = false;
    float popupIconTexW = 0.0f;
    bool popupHasButton = false;
    bool inSpeed = false;
    int speedCallIdx = 0;
};
HudScopeState g_hud;

struct UiBarState {
    void* bar = nullptr;
    float scale = 1.0f;
    bool horiz = false;
    bool shadow = false;
    int textCallIdx = 0;
};
UiBarState g_uiBar;

std::atomic<int> g_subSize{ 100 };
std::atomic<bool> g_subBox{ false };
std::atomic<int> g_centreDot{ 100 };

struct SubtitleState {
    bool active = false;
    float scale = 1.0f;
    int callIdx = 0;
    int fontPct = 100;
    bool capture = false;
    void* font = nullptr;
    float outline[4]{};
};
SubtitleState g_sub;

// Re-entrancy guard stack for FUIDockingSet pixel padding scaling (prevents self-dock double-scaling).
void* g_scaledDockPads[16];
int g_scaledDockDepth = 0;

bool IsDockPadScaled(void* dockPad) {
    for (int i = 0; i < g_scaledDockDepth; ++i)
        if (g_scaledDockPads[i] == dockPad) return true;
    return false;
}

// ---- Native hooks: UI-07 MultiFont & UI viewport width clamp

using MultiFontPage_t = int(__fastcall*)(void*, void*, float);
using MultiFontFloat_t = float(__fastcall*)(void*, void*, float);
MultiFontPage_t oMultiFontPage = nullptr;
MultiFontFloat_t oMultiFontScale = nullptr;
MultiFontFloat_t oMultiFontAuthored = nullptr;

inline float EffectiveFontHeight(float heightTest) {
    float w = 0.0f, h = 0.0f;
    if (!GetViewportSize(w, h)) return heightTest;
    if (g_sub.fontPct != 100) return ub::subtitles::ScaledFontHeight(w, h, g_sub.fontPct);
    return ClampFontHeight(heightTest, h);
}

int __fastcall HookMultiFontPage(void* font, void* edx, float heightTest) {
    return oMultiFontPage(font, edx, EffectiveFontHeight(heightTest));
}

float __fastcall HookMultiFontScale(void* font, void* edx, float heightTest) {
    return oMultiFontScale(font, edx, EffectiveFontHeight(heightTest));
}

float __fastcall HookMultiFontAuthored(void* font, void* edx, float heightTest) {
    return oMultiFontAuthored(font, edx, EffectiveFontHeight(heightTest));
}

using GetVpDim_t = float(__fastcall*)(void*, void*);
constexpr uintptr_t kGetVpWidth = 0xC54C50;
constexpr uintptr_t kGetVpHeight = 0xC54CF0;

float __fastcall Clamped16x9WidthForHeight(void* screenObj, void* edx) {
    float w = ((GetVpDim_t)kGetVpWidth)(screenObj, edx);
    float h = ((GetVpDim_t)kGetVpHeight)(screenObj, edx);
    return Clamped16x9Width(w, h);
}

// ---- Native hooks: UI-02, UI-03, UI-04 Canvas draw interceptors

using UCanvasDrawTile_t = void(__fastcall*)(void*, void*, void*, float, float, float, float, float, float, float, float, void*);
UCanvasDrawTile_t oUCanvasDrawTile = nullptr;

BarPiece MatchTimeTrialBarPiece(void* hud, void* tex) {
    if (!hud || !tex) return BarPiece::None;
    if (g_offTtTopBar >= 0) {
        void** arr = &ub::At<void*>(hud, g_offTtTopBar);
        for (int i = 0; i < 3; ++i) if (arr[i] == tex) return BarPiece::Top;
    }
    if (g_offTtMidBar >= 0) {
        void** arr = &ub::At<void*>(hud, g_offTtMidBar);
        for (int i = 0; i < 3; ++i) if (arr[i] == tex) return BarPiece::Middle;
    }
    if (g_offTtBotBar >= 0) {
        void** arr = &ub::At<void*>(hud, g_offTtBotBar);
        for (int i = 0; i < 3; ++i) if (arr[i] == tex) return BarPiece::Bottom;
    }
    return BarPiece::None;
}

bool IsSpCrosshairTex(void* hud, void* tex) {
    if (!hud || !tex) return false;
    if (g_offSpUnarmedCH >= 0 && ub::At<void*>(hud, g_offSpUnarmedCH) == tex) return true;
    if (g_offSpReactionCH >= 0 && ub::At<void*>(hud, g_offSpReactionCH) == tex) return true;
    if (g_offSpWeaponCH >= 0 && ub::At<void*>(hud, g_offSpWeaponCH) == tex) return true;
    return false;
}

void __fastcall HookUCanvasDrawTile(void* canvas, void* edx, void* tex,
                                    float x, float y, float xl, float yl,
                                    float u, float v, float ul, float vl, void* linearColor) {
    if (g_hud.mode != DrawScope::None && canvas && tex) {
        float clipX = ub::At<float>(canvas, 0x48);
        float clipY = ub::At<float>(canvas, 0x4C);
        float scale = HudScale(clipY);
        if (g_hud.mode == DrawScope::Crosshair && IsSpCrosshairTex(g_hud.hud, tex)) {
            int dot = g_centreDot.load(std::memory_order_relaxed);
            if (dot <= 0) return;
            if (dot != 100) scale *= ub::subtitles::DotScale(dot);
            RectF r = ScaleCrosshairRect(x, y, xl, yl, scale);
            x = r.x; y = r.y; xl = r.w; yl = r.h;
        } else if (g_hud.mode == DrawScope::PopUp) {
            float rsx = clipX / kRefW;
            float rsy = clipY / kRefH;
            Vec2 sz = ScalePopupIconSize(xl, yl, rsx, rsy);
            xl = sz.x; yl = sz.y;
            g_hud.popupHasIcon = true;
            g_hud.popupIconTexW = (float)ub::At<int>(tex, 0xC4); // UTexture2D::SizeX
        } else if (g_hud.mode == DrawScope::TimeTrial) {
            BarPiece p = MatchTimeTrialBarPiece(g_hud.hud, tex);
            if (p != BarPiece::None) {
                TileGeom g = ScaleTimeTrialBarPiece(p, x, y, xl, yl, vl, scale);
                if (g.skip) return;
                x = g.x; y = g.y; xl = g.xl; yl = g.yl; vl = g.vl;
            }
        }
    }
    oUCanvasDrawTile(canvas, edx, tex, x, y, xl, yl, u, v, ul, vl, linearColor);
}

using ExecNative_t = void(__fastcall*)(void*, void*, ub::Frame*, void*);
ExecNative_t oCanvasDrawText = nullptr;

void __fastcall HookCanvasDrawText(void* canvas, void* edx, ub::Frame* f, void* result) {
    if (g_hud.mode == DrawScope::PopUp && canvas && g_hud.hud && g_offHudTinyFont >= 0) {
        float clipX = ub::At<float>(canvas, 0x48);
        float clipY = ub::At<float>(canvas, 0x4C);
        float rsx = clipX / kRefW;
        float rsy = clipY / kRefH;
        void* font = ub::At<void*>(canvas, 0x3C);
        void* tiny = ub::At<void*>(g_hud.hud, g_offHudTinyFont);
        bool isMsg = (font == tiny);
        float shift = PopupTextShiftX(g_hud.popupHasIcon, g_hud.popupIconTexW, g_hud.popupHasButton, isMsg, rsx, rsy);
        float& curX = ub::At<float>(canvas, 0x50);
        float savedX = curX;
        curX -= shift;
        oCanvasDrawText(canvas, edx, f, result);
        curX = savedX;
        if (!isMsg) g_hud.popupHasButton = true;
        return;
    }
    oCanvasDrawText(canvas, edx, f, result);
}

// ---- Native hooks: UI-06 TdUIRaceProgressBar & UI-08 FSubtitleManager

using FCanvasDrawTile_t = void(__cdecl*)(void*, float, float, float, float, float, float, float, float, void*, void*, int);
FCanvasDrawTile_t oFCanvasDrawTile = nullptr;

BarPiece MatchUiRaceBarResource(void* bar, void* texRes) {
    if (!bar || !texRes) return BarPiece::None;
    void** top = &ub::At<void*>(bar, 0x438);
    void** mid = &ub::At<void*>(bar, 0x42C);
    void** bot = &ub::At<void*>(bar, 0x420);
    for (int i = 0; i < 3; ++i) {
        if (top[i] && ub::At<void*>(top[i], 0xB4) == texRes) return BarPiece::Top;
        if (mid[i] && ub::At<void*>(mid[i], 0xB4) == texRes) return BarPiece::Middle;
        if (bot[i] && ub::At<void*>(bot[i], 0xB4) == texRes) return BarPiece::Bottom;
    }
    return BarPiece::None;
}

void __cdecl HookFCanvasDrawTile(void* fcanvas, float x, float y, float xl, float yl,
                                 float u, float v, float ul, float vl,
                                 void* linearColor, void* texRes, int bAlphaBlend) {
    if (g_uiBar.bar && g_uiBar.scale != 1.0f) {
        BarPiece p = MatchUiRaceBarResource(g_uiBar.bar, texRes);
        if (p != BarPiece::None) {
            TileGeom g = ScaleUiRaceBarPiece(p, x, y, xl, yl, g_uiBar.scale);
            if (g.skip) return;
            x = g.x; y = g.y; xl = g.xl; yl = g.yl;
        }
    }
    oFCanvasDrawTile(fcanvas, x, y, xl, yl, u, v, ul, vl, linearColor, texRes, bAlphaBlend);
}

using FCanvasDrawStrCentered_t = void(__cdecl*)(void*, float, float, const wchar_t*, void*, void*, int);
FCanvasDrawStrCentered_t oDrawStringCentered = nullptr;

// DrawStringCentered first measures the string with the active MultiFont.
// Verify that call and its target before installing our centered-text hook.
using StringSizeFn = void(__cdecl*)(void*, int*, int*, const wchar_t*);
StringSizeFn g_stringSize = nullptr;
StringSizeFn ResolveStringSize() {
    constexpr uintptr_t centered = 0xC41120;
    constexpr char prefix[] = "\x83\xEC\x08\x56\x8B\x74\x24\x1C\x57\x8B\x7C\x24\x24\x56\x8D"
                              "\x44\x24\x10\x50\x8D\x4C\x24\x10\x51\x57\xE8\x42\x6E\xFF\xFF";
    if (!ub::Same(centered, prefix, sizeof prefix - 1, "subtitle measurement call")) return nullptr;
    constexpr uintptr_t next = centered + sizeof prefix - 1;
    int32_t displacement;
    std::memcpy(&displacement, reinterpret_cast<const void*>(next - sizeof displacement), sizeof displacement);
    uintptr_t fn = next + displacement;
    if (!ub::Same(fn, "\xB8\x5C\x20\x00\x00\xE8\xF6\x91\x6D\x00", 10, "subtitle measurement")) return nullptr;
    return reinterpret_cast<StringSizeFn>(fn);
}

void __cdecl HookDrawStringCentered(void* fcanvas, float x, float y, const wchar_t* text,
                                    void* font, void* linearColor, int bShadow) {
    if (g_sub.capture) {
        if (g_sub.callIdx++ == 0) {
            g_sub.font = font;
            // The original colour can be a local in the call we are probing.
            if (linearColor) std::memcpy(g_sub.outline, linearColor, sizeof g_sub.outline);
            else g_sub.outline[3] = 1.0f;
        }
        return;
    }
    if (g_sub.active) {
        Vec2 d = SubtitleOutlineDelta(g_sub.callIdx++, g_sub.scale);
        x += d.x;
        y += d.y;
    } else if (g_uiBar.bar && g_uiBar.horiz && g_uiBar.scale != 1.0f) {
        int perSec = g_uiBar.shadow ? 2 : 1;
        int secIdx = g_uiBar.textCallIdx / perSec;
        ++g_uiBar.textCallIdx;
        y += UiRaceBarHorizTextShiftY(secIdx, g_uiBar.scale);
    }
    oDrawStringCentered(fcanvas, x, y, text, font, linearColor, bShadow);
}

using WidgetRender_t = void(__fastcall*)(void*, void*, void*);
WidgetRender_t oUiRaceBarRender = nullptr;

void __fastcall HookUiRaceBarRender(void* bar, void* edx, void* fcanvas) {
    UiBarState prev = g_uiBar;
    float w = 0.0f, h = 0.0f;
    float scale = GetRenderTargetSize(fcanvas, w, h) ? UiScale(w, h) : 1.0f;
    uint32_t flags = ub::At<uint32_t>(bar, 0x444);
    g_uiBar = { bar, scale, (flags & 1u) != 0, (flags & 2u) != 0, 0 };
    oUiRaceBarRender(bar, edx, fcanvas);
    g_uiBar = prev;
}

using SubDisplayAll_t = void(__fastcall*)(void*, void*, void*, IntRect*, int);
using SubTrim_t = void(__fastcall*)(void*, void*, void*, IntRect*);
using SubDisplayOne_t = void(__fastcall*)(void*, void*, void*, const wchar_t*, IntRect*, void*, int);
SubDisplayAll_t oSubDisplayAll = nullptr;
SubTrim_t oSubTrim = nullptr;
SubDisplayOne_t oSubDisplayOne = nullptr;

void __fastcall HookSubDisplayAll(void* mgr, void* edx, void* fcanvas, IntRect* rect, int bTop) {
    float w = 0.0f, h = 0.0f;
    if (rect && GetRenderTargetSize(fcanvas, w, h)) {
        // Recompute when wider than 16:9 (where UGameViewportClient_Draw underflowed YPad to +2 billion).
        if (w > h * kAspect16x9 + 0.5f || rect->minY < 0 || rect->maxY > (int)h + 4) {
            float minX = 0.0f, minY = 0.15f, maxX = 1.0f, maxY = 0.85f;
            void* eng = ub::Global<void*>(kGEngine);
            void* gvc = eng ? ub::At<void*>(eng, 0x2C8) : nullptr;
            if (gvc) {
                minX = ub::At<float>(gvc, 0xCC);
                minY = ub::At<float>(gvc, 0xD0);
                maxX = ub::At<float>(gvc, 0xD4);
                maxY = ub::At<float>(gvc, 0xD8);
            }
            *rect = ComputeSubtitleRect(w, h, minX, minY, maxX, maxY);
        }
    }
    int prevPct = g_sub.fontPct;
    g_sub.fontPct = g_stringSize ? g_subSize.load(std::memory_order_relaxed) : 100;
    oSubDisplayAll(mgr, edx, fcanvas, rect, bTop);
    g_sub.fontPct = prevPct;
}

void __fastcall HookSubTrim(void* mgr, void* edx, void* fcanvas, IntRect* rect) {
    float w = 0.0f, h = 0.0f;
    if (rect && GetRenderTargetSize(fcanvas, w, h)) {
        *rect = TrimSubtitleRect(w, h, *rect);
        return;
    }
    oSubTrim(mgr, edx, fcanvas, rect);
}

void __fastcall HookSubDisplayOne(void* mgr, void* edx, void* fcanvas, const wchar_t* text,
                                  IntRect* rect, void* linearColor, int bTop) {
    int sz = g_subSize.load(std::memory_order_relaxed);
    bool box = g_subBox.load(std::memory_order_relaxed);
    float w = 0.0f, h = 0.0f;
    bool haveRt = GetRenderTargetSize(fcanvas, w, h);
    if ((sz == 100 && !box) || !g_stringSize || !haveRt || !rect || !text || !*text) {
        SubtitleState prev = g_sub;
        g_sub = { true, haveRt ? UiScale(w, h) : 1.0f, 0, 100, false, nullptr, {} };
        oSubDisplayOne(mgr, edx, fcanvas, text, rect, linearColor, bTop);
        g_sub = prev;
        return;
    }
    SubtitleState prev = g_sub;
    IntRect probe{ 0, 0, 10000, 10000 };
    g_sub = { false, 1.0f, 0, sz, true, nullptr, {} };
    oSubDisplayOne(mgr, edx, fcanvas, L"Ag", &probe, linearColor, 0);
    float step = float(10000 - probe.maxY);
    void* font = g_sub.font;
    g_sub.capture = false;
    if (!font || !(step >= 1.0f)) {
        oSubDisplayOne(mgr, edx, fcanvas, text, rect, linearColor, bTop);
        g_sub = prev;
        return;
    }

    using namespace ub::subtitles;
    SubRect avail = SanitizeRegion(w, h, { rect->minX, rect->minY, rect->maxX, rect->maxY });
    LineSpan spans[kMaxLines]{};
    wchar_t buf[512];
    const float safeWidth = float(avail.maxX - avail.minX);
    int n = WrapLines(text, safeWidth, [&](const wchar_t* s, size_t len) {
        // Force a break before a span would exceed the drawing buffer.
        if (len >= std::size(buf)) return safeWidth + 1.0f;
        std::wmemcpy(buf, s, len);
        buf[len] = 0;
        int width = 0, height = 0;
        g_stringSize(font, &width, &height, buf);
        return float(width);
    }, spans);
    PlacedBlock placed = LayoutBlock(w, h, avail, spans, n, step, bTop != 0, box);
    *rect = { placed.remaining.minX, placed.remaining.minY, placed.remaining.maxX, placed.remaining.maxY };

    if (placed.hasBox) {
        struct Color { float r, g, b, a; } dark{ 0.0f, 0.0f, 0.0f, 0.55f };
        oFCanvasDrawTile(fcanvas, placed.box.x, placed.box.y, placed.box.w, placed.box.h,
                         0.0f, 0.0f, 1.0f, 1.0f, &dark, nullptr, 1);
    }
    float outOff = std::max(1.0f, UiScale(w, h) * SizeScale(sz));
    const float dx[4] = { -outOff, -outOff,  outOff,  outOff };
    const float dy[4] = { -outOff,  outOff,  outOff, -outOff };
    for (int i = 0; i < placed.lineCount; ++i) {
        const auto& sp = spans[placed.firstLine + i];
        size_t copyLen = sp.len;
        std::wmemcpy(buf, text + sp.start, copyLen);
        buf[copyLen] = 0;
        for (int k = 0; k < 4; ++k)
            oDrawStringCentered(fcanvas, placed.centerX + dx[k], placed.lineY[i] + dy[k], buf, font, g_sub.outline, 0);
        oDrawStringCentered(fcanvas, placed.centerX, placed.lineY[i], buf, font, linearColor, 0);
    }
    g_sub = prev;
}

// ---- Native hooks: UI-09 UIPADDINGEVAL_Pixels dock padding scaling

using ResolveFace_t = void(__fastcall*)(void*, void*, int);
using GetDockPad_t = float(__fastcall*)(void*, void*, void*, int, int);
ResolveFace_t oResolveFace = nullptr;
GetDockPad_t oGetDockPad = nullptr;

void __fastcall HookResolveFace(void* dockSet, void* edx, int face) {
    float w = 0.0f, h = 0.0f;
    if (!dockSet || !GetViewportSize(w, h)) {
        oResolveFace(dockSet, edx, face);
        return;
    }
    float scale = UiScale(w, h);
    void* dockPad = (char*)dockSet + 0x14;
    if (scale == 1.0f || IsDockPadScaled(dockPad) || g_scaledDockDepth >= 16) {
        oResolveFace(dockSet, edx, face);
        return;
    }
    float* vals = &ub::At<float>(dockSet, 0x14);
    const uint8_t* types = &ub::At<uint8_t>(dockSet, 0x24);
    float saved[4];
    bool touched = false;
    for (int i = 0; i < 4; ++i) {
        saved[i] = vals[i];
        if (types[i] == 0 && vals[i] != 0.0f) { // UIPADDINGEVAL_Pixels
            vals[i] = ScaleDockPaddingPixels(vals[i], w, h);
            touched = true;
        }
    }
    if (!touched) {
        oResolveFace(dockSet, edx, face);
        return;
    }
    g_scaledDockPads[g_scaledDockDepth++] = dockPad;
    oResolveFace(dockSet, edx, face);
    --g_scaledDockDepth;
    for (int i = 0; i < 4; ++i) vals[i] = saved[i];
}

float __fastcall HookGetDockPad(void* dockPad, void* edx, void* owner, int face, int outputType) {
    float w = 0.0f, h = 0.0f;
    if (!dockPad || face < 0 || face >= 4 || IsDockPadScaled(dockPad) || !GetViewportSize(w, h))
        return oGetDockPad(dockPad, edx, owner, face, outputType);
    uint8_t storedType = ub::At<uint8_t>(dockPad, 0x10 + face);
    float scale = UiScale(w, h);
    if (storedType != 0 || scale == 1.0f)
        return oGetDockPad(dockPad, edx, owner, face, outputType);
    float& val = ub::At<float>(dockPad, face * 4);
    if (val == 0.0f) return oGetDockPad(dockPad, edx, owner, face, outputType);
    if (outputType == 0) return ScaleDockPaddingPixels(val, w, h);
    float saved = val;
    val = ScaleDockPaddingPixels(saved, w, h);
    float res = oGetDockPad(dockPad, edx, owner, face, outputType);
    val = saved;
    return res;
}

// ---- Native hook: UI-12 TdHudHitIndicator square aspect preservation

WidgetRender_t oHitIndRender = nullptr;
void __fastcall HookHitIndRender(void* widget, void* edx, void* fcanvas) {
    if (!widget) return;
    float* bounds = &ub::At<float>(widget, 0x200);
    float savedL = bounds[0], savedR = bounds[2];
    SquareHitIndicatorBounds(bounds);
    oHitIndRender(widget, edx, fcanvas);
    bounds[0] = savedL;
    bounds[2] = savedR;
}

// ---- Script hooks (installed at EngineReady)

void OnComputeHUDPosition(ub::ScriptCall& c) {
    void* canvas = ub::At<void*>(c.self, g_offHudCanvas);
    Vec2* outPos = OutParmPtr<Vec2>(c.f, g_fnCompute.outFinalPos);
    if (!canvas || !outPos) {
        c.original();
        return;
    }
    float clipX = ub::At<float>(canvas, 0x48);
    float clipY = ub::At<float>(canvas, 0x4C);
    if (!(clipX > 0.0f) || !(clipY > 0.0f)) {
        c.original();
        return;
    }
    *outPos = ComputeCornerAnchoredHUDPos(
        c.local<float>(g_fnCompute.posX),
        c.local<float>(g_fnCompute.posY),
        c.local<float>(g_fnCompute.width),
        c.local<float>(g_fnCompute.height),
        clipX, clipY);
}

void OnSpDrawLivingHUD(ub::ScriptCall& c) {
    HudScopeState prev = g_hud;
    g_hud.mode = DrawScope::Crosshair;
    g_hud.hud = c.self;
    c.original();
    g_hud = prev;
}

void OnSpDrawPopUp(ub::ScriptCall& c) {
    HudScopeState prev = g_hud;
    g_hud.mode = DrawScope::PopUp;
    g_hud.hud = c.self;
    g_hud.popupHasIcon = false;
    g_hud.popupIconTexW = 0.0f;
    g_hud.popupHasButton = false;
    c.original();
    g_hud = prev;
}

void OnTtDrawLivingHUD(ub::ScriptCall& c) {
    HudScopeState prev = g_hud;
    g_hud.mode = DrawScope::TimeTrial;
    g_hud.hud = c.self;
    c.original();
    g_hud = prev;
}

void OnTtDrawSpeed(ub::ScriptCall& c) {
    bool prevIn = g_hud.inSpeed;
    int prevIdx = g_hud.speedCallIdx;
    g_hud.inSpeed = true;
    g_hud.speedCallIdx = 0;
    c.original();
    g_hud.inSpeed = prevIn;
    g_hud.speedCallIdx = prevIdx;
}

void OnDrawTextWithOutLine(ub::ScriptCall& c) {
    if (g_hud.inSpeed && g_offHudCanvas >= 0 && g_offDrawTextOutX >= 0) {
        int idx = g_hud.speedCallIdx++;
        if (idx == 1) {
            void* canvas = ub::At<void*>(c.self, g_offHudCanvas);
            if (canvas) {
                float clipX = ub::At<float>(canvas, 0x48);
                float clipY = ub::At<float>(canvas, 0x4C);
                c.local<float>(g_offDrawTextOutX) -= SpeedUnitExcessX(clipX, clipY);
            }
        }
    }
    c.original();
}

// ---- Module lifecycle

bool Early() {
    if (!ub::CfgBool("UI", "ScaleHUD", true)) return true;
    char v[32];
    ub::CfgStr("UI", "SubtitleSize", "100", v, sizeof v);
    g_subSize.store(ub::subtitles::ClampSizePct(ub::subtitles::ParseIntOr(v, 100)), std::memory_order_relaxed);
    g_subBox.store(ub::CfgBool("UI", "SubtitleBox", false), std::memory_order_relaxed);
    ub::CfgStr("UI", "CentreDot", "100", v, sizeof v);
    g_centreDot.store(ub::subtitles::ClampDotPct(ub::subtitles::ParseIntOr(v, 100)), std::memory_order_relaxed);
    bool ok = true;

    // UI-07: Ultrawide font height clamp (MultiFont GetResolutionPageIndex, GetScalingFactor, GetAuthoredViewportHeight)
    ok &= ub::HookFn(0xE75C30, (void*)HookMultiFontPage, (void**)&oMultiFontPage, "\xD9\x44\x24\x04\x56\x8B\xF1", 7, "MultiFont GetResolutionPageIndex");
    ok &= ub::HookFn(0xE75CB0, (void*)HookMultiFontScale, (void**)&oMultiFontScale, "\xD9\x44\x24\x04\x56\x8B\xF1", 7, "MultiFont GetScalingFactor");
    ok &= ub::HookFn(0xE75C70, (void*)HookMultiFontAuthored, (void**)&oMultiFontAuthored, "\xD9\x44\x24\x04\x56\x8B\xF1", 7, "MultiFont GetAuthoredViewportHeight");

    // UI-07: Six UI string/list call sites computing ViewportWidth * (9/16) directly for padding/row heights
    ok &= ub::PatchCall(0xC8776A, 0xC54C50, (void*)Clamped16x9WidthForHeight, "UIList GetRowHeight 16:9 width");
    ok &= ub::PatchCall(0xC90A7E, 0xC54C50, (void*)Clamped16x9WidthForHeight, "UIComp_ListPresenter AutoSize 16:9 width");
    ok &= ub::PatchCall(0xC92B3B, 0xC54C50, (void*)Clamped16x9WidthForHeight, "UIComp_DrawString AutoSize 16:9 width");
    ok &= ub::PatchCall(0xC93706, 0xC54C50, (void*)Clamped16x9WidthForHeight, "UIComp_DrawString RefreshValue 16:9 width");
    ok &= ub::PatchCall(0xC97770, 0xC54C50, (void*)Clamped16x9WidthForHeight, "UIComp_DrawStringEditbox 16:9 width");
    ok &= ub::PatchCall(0xC987BA, 0xC54C50, (void*)Clamped16x9WidthForHeight, "UIComp_ListPresenter Render 16:9 width");

    // UI-02, UI-03, UI-04: Scoped UCanvas tile & text interceptors
    ok &= ub::HookFn(0xC3E490, (void*)HookUCanvasDrawTile, (void**)&oUCanvasDrawTile, "\x8B\x51\x6C\x85\xD2\x0F\x84\x2B\x01\x00\x00", 11, "UCanvas DrawTile");
    ok &= ub::HookFn(0xC3F4C0, (void*)HookCanvasDrawText, (void**)&oCanvasDrawText, "\x6A\xFF\x68\x68\xFD\x97\x01", 7, "UCanvas DrawText");

    // UI-06, UI-08: Scoped FCanvas tile & centered string interceptors + TdUIRaceProgressBar
    auto sizeFn = ResolveStringSize();
    ok &= ub::HookFn(0xC3D0F0, (void*)HookFCanvasDrawTile, (void**)&oFCanvasDrawTile, "\x55\x8B\xEC\x83\xE4\xF0", 6, "FCanvas DrawTile");
    ok &= ub::HookFn(0xC41120, (void*)HookDrawStringCentered, (void**)&oDrawStringCentered, "\x83\xEC\x08\x56\x8B\x74\x24\x1C", 8, "FCanvas DrawStringCentered");
    ok &= ub::HookFn(0x1279360, (void*)HookUiRaceBarRender, (void**)&oUiRaceBarRender, "\x55\x8B\xEC\x83\xE4\xF0", 6, "TdUIRaceProgressBar Render");

    // UI-08: FSubtitleManager ultrawide underflow fix + outline scaling
    ok &= ub::HookFn(0xF95AD0, (void*)HookSubDisplayAll, (void**)&oSubDisplayAll, "\x51\xA1\x20\x8B\xFF\x01", 6, "FSubtitleManager DisplaySubtitles");
    ok &= ub::HookFn(0xF93240, (void*)HookSubTrim, (void**)&oSubTrim, "\x83\xEC\x08\x53\x55\x56", 6, "FSubtitleManager TrimRegionToSafeZone");
    ok &= ub::HookFn(0xF93EC0, (void*)HookSubDisplayOne, (void**)&oSubDisplayOne, "\x6A\xFF\x68\xB8\xFE\x9A\x01", 7, "FSubtitleManager DisplaySubtitle");

    if (ok) g_stringSize = sizeFn;

    // UI-09: Fixed-pixel UI dock padding scaling
    ok &= ub::HookFn(0xC241A0, (void*)HookResolveFace, (void**)&oResolveFace, "\x83\xEC\x30\x53\x8B\x5C\x24\x38", 8, "FUIDockingSet ResolveFacePosition");
    ok &= ub::HookFn(0xC21740, (void*)HookGetDockPad, (void**)&oGetDockPad, "\x53\x8B\x5C\x24\x08\x85\xDB", 7, "FUIDockingSet GetDockPadding");

    // UI-12: TdHudHitIndicator square aspect preservation
    ok &= ub::HookFn(0x12638A0, (void*)HookHitIndRender, (void**)&oHitIndRender, "\x51\x55\x8B\x6C\x24\x0C", 6, "TdHudHitIndicator Render");

    return ok;
}

void EngineReady() {
    if (!ub::CfgBool("UI", "ScaleHUD", true)) return;
    ub::RegisterMenuSetting("UI", "SubtitleSize", [](const char* v) { g_subSize.store(ub::subtitles::ClampSizePct(ub::subtitles::ParseIntOr(v, 100)), std::memory_order_relaxed); });
    ub::RegisterMenuSetting("UI", "SubtitleBox", [](const char* v) { g_subBox.store(v && *v != '0', std::memory_order_relaxed); });
    ub::RegisterMenuSetting("UI", "CentreDot", [](const char* v) { g_centreDot.store(ub::subtitles::ClampDotPct(ub::subtitles::ParseIntOr(v, 100)), std::memory_order_relaxed); });

    void* clsHud = ub::FindObject("Class", "TdGame.TdHUD");
    void* clsSp = ub::FindObject("Class", "TdGame.TdSPHUD");
    void* clsTt = ub::FindObject("Class", "TdGame.TdTimeTrialHUD");

    g_offHudCanvas = ub::FieldOffset(clsHud, "Canvas");
    g_offHudTinyFont = ub::FieldOffset(clsHud, "TinyFont");
    g_offSpUnarmedCH = ub::FieldOffset(clsSp, "UnarmedCrossHair");
    g_offSpReactionCH = ub::FieldOffset(clsSp, "ReactionCrossHair");
    g_offSpWeaponCH = ub::FieldOffset(clsSp, "WeaponCrossHair");
    g_offTtTopBar = ub::FieldOffset(clsTt, "TopBar");
    g_offTtMidBar = ub::FieldOffset(clsTt, "MiddleBar");
    g_offTtBotBar = ub::FieldOffset(clsTt, "BottomBar");

    void* fnCompute = ub::FindObject("Function", "TdGame.TdHUD.ComputeHUDPosition");
    if (fnCompute && g_offHudCanvas >= 0) {
        g_fnCompute.posX = ub::FieldOffset(fnCompute, "PosX");
        g_fnCompute.posY = ub::FieldOffset(fnCompute, "PosY");
        g_fnCompute.width = ub::FieldOffset(fnCompute, "Width");
        g_fnCompute.height = ub::FieldOffset(fnCompute, "Height");
        g_fnCompute.outFinalPos = FindOutParm(fnCompute, "FinalPos");
        if (g_fnCompute.posX >= 0 && g_fnCompute.posY >= 0 && g_fnCompute.width >= 0 &&
            g_fnCompute.height >= 0 && g_fnCompute.outFinalPos.prop) {
            ub::HookScript("TdGame.TdHUD.ComputeHUDPosition", OnComputeHUDPosition);
        } else {
            ub::Log("SKIP hud ComputeHUDPosition: missing param offsets");
        }
    }

    if (g_offSpUnarmedCH >= 0 && g_offSpReactionCH >= 0 && g_offSpWeaponCH >= 0)
        ub::HookScript("TdGame.TdSPHUD.DrawLivingHUD", OnSpDrawLivingHUD);
    else
        ub::Log("SKIP hud TdSPHUD.DrawLivingHUD: missing crosshair fields");

    if (g_offHudTinyFont >= 0)
        ub::HookScript("TdGame.TdSPHUD.DrawPopUp", OnSpDrawPopUp);
    else
        ub::Log("SKIP hud TdSPHUD.DrawPopUp: missing TinyFont offset");

    if (g_offTtTopBar >= 0 && g_offTtMidBar >= 0 && g_offTtBotBar >= 0)
        ub::HookScript("TdGame.TdTimeTrialHUD.DrawLivingHUD", OnTtDrawLivingHUD);
    else
        ub::Log("SKIP hud TdTimeTrialHUD.DrawLivingHUD: missing progress bar fields");

    void* fnOutline = ub::FindObject("Function", "TdGame.TdHUD.DrawTextWithOutLine");
    if (fnOutline && g_offHudCanvas >= 0) {
        g_offDrawTextOutX = ub::FieldOffset(fnOutline, "XPos");
        if (g_offDrawTextOutX >= 0) {
            ub::HookScript("TdGame.TdTimeTrialHUD.DrawSpeed", OnTtDrawSpeed);
            ub::HookScript("TdGame.TdHUD.DrawTextWithOutLine", OnDrawTextWithOutLine);
        }
    }
}

} // namespace

UB_MODULE(hud, "HUDScale", Early, EngineReady, nullptr, nullptr);
