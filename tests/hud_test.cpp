// Offline tests for src/ui/hud.cpp: verifies every HUD/UI scaling helper across 720p..8K and
// 16:9, 21:9, 32:9, 16:10, 4:3, plus OutParmRec writing for TdHUD.ComputeHUDPosition.
#include "../src/ui/hud.cpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ub {
void Log(const char*, ...) {}
bool CfgBool(const char*, const char*, bool def) { return def; }
bool Same(uintptr_t, const void*, size_t, const char*) { return false; }
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { return true; }
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool HookScript(const char*, ScriptHandler) { return true; }
void ScriptCall::original() { done = true; }
ModuleReg::ModuleReg(Module*) {}
} // namespace ub

static int g_fails = 0;

static void Check(const char* what, double got, double want, double tol = 0.01) {
    bool ok = std::fabs(got - want) <= tol;
    if (!ok) ++g_fails;
    printf("%-4s %-54s got %10.3f  want %10.3f\n", ok ? "ok" : "FAIL", what, got, want);
}

static void CheckBool(const char* what, bool got, bool want) {
    bool ok = (got == want);
    if (!ok) ++g_fails;
    printf("%-4s %-54s got %10s  want %10s\n", ok ? "ok" : "FAIL", what, got ? "true" : "false", want ? "true" : "false");
}

struct Res { const char* name; float w, h; float wantEffH; };

int main() {
    CheckBool("Unknown centered-text code disables custom measurement", ResolveStringSize() == nullptr, true);
    const Res modes[] = {
        { "720p 16:9",  1280,  720,  720 },
        { "1080p 16:9", 1920, 1080, 1080 },
        { "1440p 16:9", 2560, 1440, 1440 },
        { "4K 16:9",    3840, 2160, 2160 },
        { "8K 16:9",    7680, 4320, 4320 },
        { "21:9 1080",  2560, 1080, 1080 },
        { "21:9 1440",  3440, 1440, 1440 },
        { "32:9 1080",  3840, 1080, 1080 },
        { "32:9 1440",  5120, 1440, 1440 },
        { "16:10 1200", 1920, 1200, 1080 },
        { "16:10 1600", 2560, 1600, 1440 },
        { "4:3 768",    1024,  768,  576 },
    };

    // 1. Effective16x9Height, Clamped16x9Width, ClampFontHeight
    for (const auto& m : modes) {
        char buf[96];
        snprintf(buf, sizeof buf, "Effective16x9Height %s", m.name);
        Check(buf, Effective16x9Height(m.w, m.h), m.wantEffH, 0.01);

        float clampedW = Clamped16x9Width(m.w, m.h);
        snprintf(buf, sizeof buf, "Clamped16x9Width*9/16 %s", m.name);
        Check(buf, clampedW * (9.0f / 16.0f), m.wantEffH, 0.01);

        float stockFontH = m.w * 0.56249994f;
        snprintf(buf, sizeof buf, "ClampFontHeight(W*9/16) %s", m.name);
        Check(buf, ClampFontHeight(stockFontH, m.h), m.wantEffH, 0.05);
    }

    // 2. UI-01: ComputeHUDPosition — exact match at 1280x720 & 1920x1080, corner-anchored on 21:9 & 32:9
    {
        // Reference 1280x720: bit-for-bit stock
        Vec2 p = ComputeCornerAnchoredHUDPos(96, 80, 0, 0, 1280, 720);
        Check("ComputeHUDPos 720p left X", p.x, 96.0, 1e-4);
        Check("ComputeHUDPos 720p left Y", p.y, 80.0, 1e-4);

        p = ComputeCornerAnchoredHUDPos(1056, 55, 0, 0, 1280, 720);
        Check("ComputeHUDPos 720p right X", p.x, 1056.0, 1e-4);
        Check("ComputeHUDPos 720p right Y", p.y, 55.0, 1e-4);

        p = ComputeCornerAnchoredHUDPos(-1244, -705, 64, 64, 1280, 720);
        Check("ComputeHUDPos 720p neg X", p.x, 1244.0 - 64.0, 1e-4);
        Check("ComputeHUDPos 720p neg Y", p.y, 705.0 - 64.0, 1e-4);

        // Reference 1920x1080: identical to stock
        p = ComputeCornerAnchoredHUDPos(1056, 55, 0, 0, 1920, 1080);
        Check("ComputeHUDPos 1080p right X", p.x, 1584.0, 1e-4);
        Check("ComputeHUDPos 1080p right Y", p.y, 82.5, 1e-4);

        // 21:9 (3440x1440, scale=2): corner margins equal 2560x1440 (192 from left, 448 from right)
        p = ComputeCornerAnchoredHUDPos(96, 80, 0, 0, 3440, 1440);
        Check("ComputeHUDPos 21:9 left margin", p.x, 192.0, 1e-3);
        p = ComputeCornerAnchoredHUDPos(1056, 55, 0, 0, 3440, 1440);
        Check("ComputeHUDPos 21:9 right margin", 3440.0 - p.x, 448.0, 1e-3);
        p = ComputeCornerAnchoredHUDPos(640, 500, 0, 0, 3440, 1440);
        Check("ComputeHUDPos 21:9 center X", p.x, 1720.0, 1e-3);

        // 32:9 (5120x1440, scale=2): corner margins still 192 from left, 448 from right
        p = ComputeCornerAnchoredHUDPos(96, 80, 0, 0, 5120, 1440);
        Check("ComputeHUDPos 32:9 left margin", p.x, 192.0, 1e-3);
        p = ComputeCornerAnchoredHUDPos(1056, 55, 0, 0, 5120, 1440);
        Check("ComputeHUDPos 32:9 right margin", 5120.0 - p.x, 448.0, 1e-3);
        p = ComputeCornerAnchoredHUDPos(640, 500, 0, 0, 5120, 1440);
        Check("ComputeHUDPos 32:9 center X", p.x, 2560.0, 1e-3);
    }

    // 3. UI-02: Crosshairs cover exact same height fraction and stay centered & square
    for (const auto& m : modes) {
        float sc = HudScale(m.h);
        float stockX = m.w * 0.5f - 8.0f, stockY = m.h * 0.5f - 8.0f;
        RectF r = ScaleCrosshairRect(stockX, stockY, 16.0f, 16.0f, sc);
        char buf[96];
        snprintf(buf, sizeof buf, "Crosshair 16px height share %s", m.name);
        Check(buf, r.h / m.h, 16.0 / 720.0, 1e-5);
        snprintf(buf, sizeof buf, "Crosshair square %s", m.name);
        Check(buf, r.w, r.h, 1e-4);
        snprintf(buf, sizeof buf, "Crosshair centered X %s", m.name);
        Check(buf, r.x + 0.5f * r.w, m.w * 0.5f, 1e-3);
    }

    // 4. UI-03: PopUp icon stays square and cursor spacing matches uniform scale
    {
        // 720p: unchanged
        Vec2 s720 = ScalePopupIconSize(32, 32, 1.0f, 1.0f);
        Check("PopUp icon 720p W", s720.x, 32.0, 1e-4);
        Check("PopUp text shift 720p", PopupTextShiftX(true, 32, true, true, 1.0f, 1.0f), 0.0, 1e-4);

        // 32:9 (5120x1440): rsx=4, rsy=2 -> icon drawn at 128x64 in stock becomes 64x64
        Vec2 s32 = ScalePopupIconSize(32 * 4.0f, 32 * 2.0f, 4.0f, 2.0f);
        Check("PopUp icon 32:9 W", s32.x, 64.0, 1e-4);
        Check("PopUp icon 32:9 H", s32.y, 64.0, 1e-4);
        // Stock cursor after icon+button: (32+32)*4 + XL + 16*4; wanted: (32+32)*2 + XL + 16*2 -> shift = 160
        Check("PopUp text shift 32:9", PopupTextShiftX(true, 32, true, true, 4.0f, 2.0f), 160.0, 1e-4);
    }

    // 5. UI-04: Time Trial HUD progress bar pieces scale cleanly with zero seams and identity at 720p
    {
        // 720p (scale=1): identity
        TileGeom t720 = ScaleTimeTrialBarPiece(BarPiece::Top, 106, 100, 20, 8, 8, 1.0f);
        TileGeom m720 = ScaleTimeTrialBarPiece(BarPiece::Middle, 106, 108, 20, 184, 184, 1.0f);
        TileGeom b720 = ScaleTimeTrialBarPiece(BarPiece::Bottom, 106, 292, 20, 10, 10, 1.0f);
        Check("TT bar 720p top W", t720.xl, 20.0, 1e-4);
        Check("TT bar 720p mid H", m720.yl, 184.0, 1e-4);
        Check("TT bar 720p bot Y", b720.y, 292.0, 1e-4);

        // 4K (scale=3): segment height 200*3 = 600, CurrentHeight=300, OldHeight=900, posX=330
        TileGeom t4k = ScaleTimeTrialBarPiece(BarPiece::Top, 330 - 4, 300, 20, 8, 8, 3.0f);
        TileGeom m4k = ScaleTimeTrialBarPiece(BarPiece::Middle, 330 - 4, 308, 20, 600 - 16, 600 - 16, 3.0f);
        TileGeom b4k = ScaleTimeTrialBarPiece(BarPiece::Bottom, 330 - 4, 900 - 8, 20, 10, 10, 3.0f);
        Check("TT bar 4K top X", t4k.x, 330 - 12, 1e-4);
        Check("TT bar 4K top W", t4k.xl, 60.0, 1e-4);
        Check("TT bar 4K top H", t4k.yl, 24.0, 1e-4);
        Check("TT bar 4K mid Y joins top", m4k.y, t4k.y + t4k.yl, 1e-4);
        Check("TT bar 4K mid bottom joins bot", m4k.y + m4k.yl, b4k.y, 1e-4);
        Check("TT bar 4K bot H", b4k.yl, 30.0, 1e-4);
        Check("TT bar 4K mid VL density", m4k.vl, 184.0, 1e-4);

        // Very short segment skips negative middle cleanly
        TileGeom mShort = ScaleTimeTrialBarPiece(BarPiece::Middle, 326, 308, 20, 20 - 16, 4, 3.0f);
        CheckBool("TT bar short segment skips middle", mShort.skip, true);
    }

    // 6. UI-05: Speed unit spacing
    Check("SpeedUnitExcessX 720p", SpeedUnitExcessX(1280, 720), 0.0, 1e-4);
    Check("SpeedUnitExcessX 1080p", SpeedUnitExcessX(1920, 1080), 0.0, 1e-4);
    Check("SpeedUnitExcessX 32:9 1440p", SpeedUnitExcessX(5120, 1440), 84.0, 1e-4);
    Check("SpeedUnitExcessX 16:10 1200p", SpeedUnitExcessX(1920, 1200), 0.0, 1e-4);

    // 7. UI-06: TdUIRaceProgressBar (menu/end-of-race widget)
    {
        TileGeom t4k = ScaleUiRaceBarPiece(BarPiece::Top, 100, 200, 20, 8, 3.0f);
        TileGeom m4k = ScaleUiRaceBarPiece(BarPiece::Middle, 100, 208, 20, 300 - 20, 3.0f);
        TileGeom b4k = ScaleUiRaceBarPiece(BarPiece::Bottom, 100, 500 - 12, 20, 16, 3.0f);
        Check("UI race bar 4K top W", t4k.xl, 60.0, 1e-4);
        Check("UI race bar 4K mid joins top", m4k.y, t4k.y + t4k.yl, 1e-4);
        Check("UI race bar 4K mid joins bot", m4k.y + m4k.yl, b4k.y, 1e-4);
        Check("UI race bar 4K bot H", b4k.yl, 48.0, 1e-4);
        Check("UI race bar horiz text shift even 720p", UiRaceBarHorizTextShiftY(0, 1.0f), 0.0, 1e-4);
        Check("UI race bar horiz text shift odd 4K", UiRaceBarHorizTextShiftY(1, 3.0f), 28.0, 1e-4);
    }

    // 8. UI-08: Subtitles — no ultrawide overflow, centered 16:9 safe box, scaled outline
    for (const auto& m : modes) {
        IntRect r = TrimSubtitleRect(m.w, m.h, ComputeSubtitleRect(m.w, m.h, 0.0f, 0.15f, 1.0f, 0.85f));
        char buf[96];
        snprintf(buf, sizeof buf, "Subtitle in-bounds %s", m.name);
        bool inBounds = (r.minX >= 0 && r.maxX <= (int)m.w && r.minY >= 0 && r.maxY <= (int)m.h && r.minX < r.maxX && r.minY < r.maxY);
        CheckBool(buf, inBounds, true);
        snprintf(buf, sizeof buf, "Subtitle centered X %s", m.name);
        Check(buf, 0.5 * (r.minX + r.maxX), 0.5 * m.w, 1.5);
    }
    {
        IntRect r720 = TrimSubtitleRect(1280, 720, ComputeSubtitleRect(1280, 720, 0.0f, 0.15f, 1.0f, 0.85f));
        Check("Subtitle 720p minX", r720.minX, 128, 0.5);
        Check("Subtitle 720p maxX", r720.maxX, 1152, 0.5);
        Check("Subtitle 720p minY", r720.minY, 108, 0.5);
        Check("Subtitle 720p maxY", r720.maxY, 612, 0.5);

        // Outline delta: 0 at 720p, ±2 at 4K (total ±3px), ±5 at 8K (total ±6px)
        Vec2 d720 = SubtitleOutlineDelta(0, 1.0f);
        Check("Subtitle outline 720p", d720.x, 0.0, 1e-4);
        Vec2 d4k = SubtitleOutlineDelta(0, 3.0f);
        Check("Subtitle outline 4K call0 X", -1.0f + d4k.x, -3.0, 1e-4);
        Vec2 d4kMain = SubtitleOutlineDelta(4, 3.0f);
        Check("Subtitle outline 4K main X", d4kMain.x, 0.0, 1e-4);
    }

    // 9. UI-09: Fixed-pixel dock padding scaling
    Check("DockPadding -20px @ 720p", ScaleDockPaddingPixels(-20.0f, 1280, 720), -20.0, 1e-4);
    Check("DockPadding -20px @ 4K", ScaleDockPaddingPixels(-20.0f, 3840, 2160), -60.0, 1e-4);
    Check("DockPadding -20px @ 8K", ScaleDockPaddingPixels(-20.0f, 7680, 4320), -120.0, 1e-4);
    Check("DockPadding -20px @ 32:9 1440p", ScaleDockPaddingPixels(-20.0f, 5120, 1440), -40.0, 1e-4);
    Check("DockPadding -20px @ 16:10 1200p", ScaleDockPaddingPixels(-20.0f, 1920, 1200), -30.0, 1e-4);

    // 10. UI-12: Hit indicator square bounds
    {
        float b[4] = { 0.375f * 3440.0f, 0.25f * 1440.0f, 0.5f * 3440.0f, (0.25f + 0.16666f) * 1440.0f };
        float oldCx = 0.5f * (b[0] + b[2]);
        float oldH = b[3] - b[1];
        SquareHitIndicatorBounds(b);
        Check("HitIndicator square W == H", b[2] - b[0], oldH, 1e-3);
        Check("HitIndicator keeps center X", 0.5f * (b[0] + b[2]), oldCx, 1e-3);
    }

    // 11. Script handler OutParmRec test for OnComputeHUDPosition (writes Frame+0x18, not f.locals)
    {
        struct FakeCanvas { uint8_t pad[0x48]; float clipX, clipY; } canvas{};
        canvas.clipX = 3440.0f;
        canvas.clipY = 1440.0f;
        struct FakeHud { uint8_t pad[0x20]; void* canvas; } hud{};
        hud.canvas = &canvas;
        g_offHudCanvas = (int)offsetof(FakeHud, canvas);

        struct Locals { float posX, posY, w, h; Vec2 dummyLocalOut; } loc{ 1056.0f, 55.0f, 0.0f, 0.0f, { -1.0f, -1.0f } };
        int fakeProp = 0x1234;
        Vec2 callerOut{ 0.0f, 0.0f };
        OutParmRec rec{ &fakeProp, (uint8_t*)&callerOut, nullptr };

        struct FullFrame {
            ub::Frame base;
            uint32_t pad14;
            OutParmRec* outParms;
        } ff{};
        static_assert(offsetof(FullFrame, outParms) == 0x18, "FFrame::OutParms must be at +0x18");
        ff.base.locals = (uint8_t*)&loc;
        ff.outParms = &rec;

        g_fnCompute = {
            (int)offsetof(Locals, posX),
            (int)offsetof(Locals, posY),
            (int)offsetof(Locals, w),
            (int)offsetof(Locals, h),
            { &fakeProp, (int)offsetof(Locals, dummyLocalOut), 1 }
        };

        ub::ScriptCall call{ &hud, ff.base, nullptr, false };
        OnComputeHUDPosition(call);
        Check("ComputeHUDPos OutParmRec writes caller X", callerOut.x, 3440.0 - 448.0, 1e-3);
        Check("ComputeHUDPos OutParmRec writes caller Y", callerOut.y, 110.0, 1e-3);
        Check("ComputeHUDPos OutParmRec leaves locals untouched", loc.dummyLocalOut.x, -1.0, 1e-4);
    }

    // 12. CentreDot (0 = hidden, 100 = today, 200 = double) & SubtitleSize/SubtitleBox hooks
    {
        static int tileCalls = 0;
        static float lastW = 0.0f, lastH = 0.0f, lastCx = 0.0f, lastCy = 0.0f;
        struct FakeTex { uint8_t pad[0xD0]; } chTex{};
        struct FakeSpHud { void* ch; } spHud{ &chTex };
        struct FakeUCanvas { uint8_t pad[0x48]; float clipX, clipY; } ucanvas{};
        ucanvas.clipX = 1920.0f; ucanvas.clipY = 1080.0f;
        g_offSpUnarmedCH = 0; g_offSpReactionCH = -1; g_offSpWeaponCH = -1;
        oUCanvasDrawTile = [](void*, void*, void*, float x, float y, float xl, float yl, float, float, float, float, void*) {
            ++tileCalls; lastW = xl; lastH = yl; lastCx = x + 0.5f * xl; lastCy = y + 0.5f * yl;
        };
        g_hud.mode = DrawScope::Crosshair; g_hud.hud = &spHud;

        g_centreDot.store(100); tileCalls = 0;
        HookUCanvasDrawTile(&ucanvas, nullptr, &chTex, 952.0f, 532.0f, 16.0f, 16.0f, 0, 0, 16, 16, nullptr);
        Check("CentreDot 100% calls", tileCalls, 1.0, 1e-4);
        Check("CentreDot 100% size @ 1080p", lastW, 24.0, 1e-4);

        g_centreDot.store(0); tileCalls = 0;
        HookUCanvasDrawTile(&ucanvas, nullptr, &chTex, 952.0f, 532.0f, 16.0f, 16.0f, 0, 0, 16, 16, nullptr);
        Check("CentreDot 0% hidden", tileCalls, 0.0, 1e-4);

        g_centreDot.store(200); tileCalls = 0;
        HookUCanvasDrawTile(&ucanvas, nullptr, &chTex, 952.0f, 532.0f, 16.0f, 16.0f, 0, 0, 16, 16, nullptr);
        Check("CentreDot 200% double @ 1080p", lastW, 48.0, 1e-4);
        Check("CentreDot 200% centered X", lastCx, 960.0, 1e-3);
        Check("CentreDot 200% centered Y", lastCy, 540.0, 1e-3);
        g_centreDot.store(100); g_hud = {};
    }

    printf("%d failures\n", g_fails);
    return g_fails != 0;
}
