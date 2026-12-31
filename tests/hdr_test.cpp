// Offline test for HDR tone-mapping curves, scRGB/PQ encoding, triangular IGN dithering,
// and frame-rate independence across 31..3968 Hz.
#define UB_HDR_TEST_ONLY
#include "../src/render/hdr.cpp"
#include <cstdio>
#include <cmath>

using namespace ub::hdr_math;

static int fails;

static void Check(const char* what, double got, double want, double tol) {
    bool ok = std::isfinite(got) && std::fabs(got - want) <= tol;
    if (!ok) {
        ++fails;
        printf("FAIL %-48s got %12.6f  want %12.6f  tol %.2e\n", what, got, want, tol);
    }
}

static void CheckTrue(const char* what, bool cond) {
    if (!cond) {
        ++fails;
        printf("FAIL %s\n", what);
    }
}

// Build a continuous 16-segment S-curve (common UE3 ColorCurves shape).
static Curve16 MakeSCurve() {
    Curve16 c{};
    auto f = [](float x) {
        float t = Clamp01(x);
        return t * t * (3.0f - 2.0f * t) * 0.25f + t * 0.75f;
    };
    for (int i = 0; i < 16; ++i) {
        float x0 = i / 16.0f;
        float x1 = (i + 1) / 16.0f;
        float y0 = f(x0), y1 = f(x1);
        float k = (y1 - y0) / (x1 - x0);
        float m = y0 - k * x0;
        c.rk[i] = k;       c.rm[i] = m;
        c.gk[i] = k;       c.gm[i] = m;
        c.bk[i] = k * 1.02f; c.bm[i] = m * 0.98f;
    }
    return c;
}

static GradeParams MakeMirrorsEdgeDefault(float invGamma = 1.0f / 2.2f) {
    // Exact defaults from TdToneMappingPostProcess.uc:
    // SceneShadows=(0,0,-0.003), SceneHighLights=(0.8,0.8,0.8), SceneMidTones=(1.3,1.3,1.3), SceneDesaturation=0.4
    GradeParams g{};
    g.inverseHighlights     = { 1.0f / 0.8f, 1.0f / 0.8f, 1.0f / 0.8f };
    g.shadowsOverHighlights = { 0.0f, 0.0f, -0.003f / 0.8f };
    g.midTones              = { 1.3f, 1.3f, 1.3f };
    g.oneMinusDesaturation  = 1.0f - 0.4f;
    g.scaledLumaWeights     = { 0.30f * 0.4f, 0.59f * 0.4f, 0.11f * 0.4f };
    g.gammaColorScale       = { 1.0f, 1.0f, 1.0f };
    g.inverseDisplayGamma   = invGamma;
    g.gammaOverlayColor     = { 0.0f, 0.0f, 0.0f };
    return g;
}

static void CheckTrueBlack() {
    for (const char* name : {"auto", "off", "false", "0", "unknown", "auto-black", "OFF-BLACK"}) {
        Mode m = ParseMode(name);
        CheckTrue("HDR selection", m.hdr == (!strcmp(name, "auto") || !strcmp(name, "unknown") || !strcmp(name, "auto-black")));
        CheckTrue("True black opt-in", m.trueBlack == (!strcmp(name, "auto-black") || !strcmp(name, "OFF-BLACK")));
    }

    GradeParams g = MakeMirrorsEdgeDefault();
    Curve16 curve = Curve16::Identity();
    Vec3 stock = EvalStockToneMap({}, g, curve);
    printf("Zero input, default grade, identity curves: %.7f %.7f %.7f\n", stock.r, stock.g, stock.b);
    CheckTrue("Stock grade lifts zero", stock.r > 0 && stock.g > 0 && stock.b > stock.r);
    auto same = [](Vec3 a, Vec3 b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
    for (bool hdr : {false, true}) {
        auto map = [&](Vec3 in) {
            return hdr ? EvalHdrToneMap(in, g, curve, 5.f) : EvalStockToneMap(in, g, curve);
        };
        Vec3 last{};
        for (int i = 0; i <= 200; ++i) {
            float v = i * 1e-6f;
            Vec3 in{v,v,v}, original = map(in), out = TrueBlack(original, in, g);
            if (!i) CheckTrue("Exact zero", same(out, {}));
            if (i == 1) CheckTrue("First dim step survives", out.r > 0 && out.g > 0 && out.b > 0);
            CheckTrue("Monotone near black", out.r >= last.r && out.g >= last.g && out.b >= last.b);
            if (i >= 100) CheckTrue("Unchanged above floor", same(out, original));
            last = out;
        }
        for (Vec3 in : {Vec3{0, .2f, 0}, Vec3{1,1,1}, Vec3{5,2,1}})
            CheckTrue("Unchanged colour and highlights", same(TrueBlack(map(in), in, g), map(in)));
        g.gammaOverlayColor = {.15f,0,0};
        CheckTrue("Preserve coloured fade", same(TrueBlack(map({}), {}, g), map({})));
        g.gammaOverlayColor = {};
    }

    // Brightness can add a nonzero intercept even at the end of a fade.
    curve.rm[0] = curve.gm[0] = curve.bm[0] = .1f;
    g.gammaColorScale = {};
    Vec3 sun{50,50,50};
    Vec3 black = TrueBlack(EvalHdrToneMap(sun, g, curve, 5.f), sun, g);
    CheckTrue("Fade reaches black in scRGB", same(EncodeScRgb(black, 240), {}));
    CheckTrue("Black stays black with SDR dither", same(ApplyDitherUnorm(black, .5f, .5f, 1.f/255), {}));
    Vec3 pq = ApplyDitherUnorm(EncodeHdr10Pq(black, 240), .5f, .5f, 1.f/1023);
    CheckTrue("Black rounds to HDR10 code zero", std::max({pq.r,pq.g,pq.b}) < .5f/1023);
}

int main() {
    CheckTrueBlack();
    const double kMaxBelowWhiteTol = 1.0 / 1023.0;

    // 1. Extended sRGB <-> Linear round-trip across [0, 125] (0..10000 nits at 80 nits ref)
    double maxRtErr = 0.0;
    for (int i = 0; i <= 10000; ++i) {
        float lin = i * 0.0125f;
        float rt  = SrgbToLinearExtScalar(LinearToSrgbExtScalar(lin));
        double err = std::fabs((double)rt - (double)lin);
        if (err > maxRtErr) maxRtErr = err;
    }
    Check("Extended sRGB round-trip max error", maxRtErr, 0.0, 1e-4);

    // 2. Identical to stock below white (< 1/1023) across multiple grading presets, brightness settings, and curves
    GradeParams presets[5] = {
        GradeParams{},                            // neutral linear
        MakeMirrorsEdgeDefault(1.0f / 2.2f),      // Mirror's Edge stock default
        MakeMirrorsEdgeDefault(1.0f / 1.8f),      // brightness slider darker
        MakeMirrorsEdgeDefault(1.0f / 2.8f),      // brightness slider brighter
        MakeMirrorsEdgeDefault(1.0f / 2.2f),      // fade to black
    };
    presets[4].gammaColorScale = { 0.25f, 0.25f, 0.25f };

    Curve16 curves[2] = { Curve16::Identity(), MakeSCurve() };
    const float peakRatios[] = { 1.0f, 2.0f, 5.0f, 7.5f, 10.0f };

    double worstBelowWhite = 0.0;
    for (int p = 0; p < 5; ++p) {
        for (int ci = 0; ci < 2; ++ci) {
            for (float pr : peakRatios) {
                // Sweep neutral + colored RGB grid in [0, 1]^3
                for (int ir = 0; ir <= 20; ++ir) {
                    for (int ig = 0; ig <= 10; ++ig) {
                        for (int ib = 0; ib <= 10; ++ib) {
                            Vec3 in = { ir * 0.05f, ig * 0.1f, ib * 0.1f };
                            Vec3 stock = EvalStockToneMap(in, presets[p], curves[ci]);
                            Vec3 hdr   = EvalHdrToneMap(in, presets[p], curves[ci], pr);
                            if (stock.r < 1.0f - 1e-5f) worstBelowWhite = std::max(worstBelowWhite, (double)std::fabs(hdr.r - stock.r));
                            if (stock.g < 1.0f - 1e-5f) worstBelowWhite = std::max(worstBelowWhite, (double)std::fabs(hdr.g - stock.g));
                            if (stock.b < 1.0f - 1e-5f) worstBelowWhite = std::max(worstBelowWhite, (double)std::fabs(hdr.b - stock.b));
                        }
                    }
                }
            }
        }
    }
    Check("Max diff vs stock below white (must be < 1/1023)", worstBelowWhite, 0.0, kMaxBelowWhiteTol);
    Check("Max diff vs stock below white (exact target)", worstBelowWhite, 0.0, 1e-6);

    // Fade-to-black must match stock exactly (zero HDR highlight leak even at 50x scene energy)
    {
        GradeParams fade = MakeMirrorsEdgeDefault();
        fade.gammaColorScale = { 0.0f, 0.0f, 0.0f };
        Vec3 stock = EvalStockToneMap({ 50.0f, 50.0f, 50.0f }, fade, Curve16::Identity());
        Vec3 out   = EvalHdrToneMap({ 50.0f, 50.0f, 50.0f }, fade, Curve16::Identity(), 5.0f);
        Check("Fade-to-black R matches stock at 50x HDR input", out.r, stock.r, 1e-6);
        Check("Fade-to-black G matches stock at 50x HDR input", out.g, stock.g, 1e-6);
        Check("Fade-to-black B matches stock at 50x HDR input", out.b, stock.b, 1e-6);
    }

    // 3. Monotone, continuous across white boundary, and bounded by peakRatio above white
    for (int p = 0; p < 4; ++p) {
        for (float pr : peakRatios) {
            float prev = -1.0f;
            bool monotone = true;
            bool bounded  = true;
            double maxJump = 0.0;
            float maxEnc = LinearToSrgbExtScalar(pr) + 1e-4f;

            // Fine sweep across [0, 3] with step 0.002 to check continuity right at white clip
            for (int i = 0; i <= 1500; ++i) {
                float x = i * 0.002f;
                Vec3 out = EvalHdrToneMap({ x, x, x }, presets[p], Curve16::Identity(), pr);
                float v = out.r;
                if (i > 0) {
                    if (v < prev - 1e-6f) monotone = false;
                    // Above 0.05 (away from 1e-4 pow floor), jump over dx=0.002 must stay small
                    if (x > 0.05f) maxJump = std::max(maxJump, (double)std::fabs(v - prev));
                }
                if (v > maxEnc) bounded = false;
                prev = v;
            }
            // Wide HDR sweep up to 200.0
            for (int i = 1; i <= 200; ++i) {
                float x = 3.0f + i * 1.0f;
                Vec3 out = EvalHdrToneMap({ x, x, x }, presets[p], Curve16::Identity(), pr);
                float v = out.r;
                if (pr > 1.0f ? (v <= prev) : (v < prev - 1e-6f)) monotone = false;
                if (v > maxEnc) bounded = false;
                prev = v;
            }
            char label[96];
            sprintf(label, "Monotone preset %d peakRatio %.1f", p, pr);
            CheckTrue(label, monotone);
            sprintf(label, "Bounded by peak preset %d peakRatio %.1f", p, pr);
            CheckTrue(label, bounded);
            sprintf(label, "Continuity max step preset %d peakRatio %.1f", p, pr);
            Check(label, maxJump, 0.0, 0.02);

            // Convergence near peak at extreme HDR input (e.g. direct sun core)
            Vec3 sun = EvalHdrToneMap({ 5000.0f, 5000.0f, 5000.0f }, presets[p], Curve16::Identity(), pr);
            float sunLin = SrgbToLinearExtScalar(sun.r);
            sprintf(label, "Asymptotic convergence to peak (preset %d pr %.1f)", p, pr);
            CheckTrue(label, sunLin >= pr * 0.99f && sunLin <= pr + 1e-4f);
        }
    }

    // 4. Exact scRGB and HDR10 ST.2084 PQ values for 0, Paper White, and Peak
    struct HdrPair { float pw, peak; };
    const HdrPair pairs[] = {
        { 200.0f,  400.0f },
        { 200.0f, 1000.0f },
        { 250.0f, 1500.0f },
        { 100.0f, 1000.0f },
        { 200.0f,  200.0f },
    };
    for (HdrPair hp : pairs) {
        char buf[96];
        // Black (0.0)
        Vec3 sc0 = EncodeScRgb({ 0.0f, 0.0f, 0.0f }, hp.pw);
        Vec3 pq0 = EncodeHdr10Pq({ 0.0f, 0.0f, 0.0f }, hp.pw);
        sprintf(buf, "scRGB black (pw=%.0f peak=%.0f)", hp.pw, hp.peak);
        Check(buf, sc0.r, 0.0, 1e-6);
        sprintf(buf, "PQ black (pw=%.0f peak=%.0f)", hp.pw, hp.peak);
        Check(buf, pq0.r, 0.0, 1e-6);

        // Paper White (Extended sRGB = 1.0 -> HUD, menus, subtitles, movies, UI white)
        Vec3 scPw = EncodeScRgb({ 1.0f, 1.0f, 1.0f }, hp.pw);
        Vec3 pqPw = EncodeHdr10Pq({ 1.0f, 1.0f, 1.0f }, hp.pw);
        double wantScPw = hp.pw / 80.0;
        double wantPqPw = NitsToPqScalar(hp.pw);
        sprintf(buf, "scRGB paper white (pw=%.0f)", hp.pw);
        Check(buf, scPw.r, wantScPw, 1e-5);
        Check(buf, scPw.g, wantScPw, 1e-5);
        Check(buf, scPw.b, wantScPw, 1e-5);
        sprintf(buf, "PQ paper white (pw=%.0f)", hp.pw);
        Check(buf, pqPw.r, wantPqPw, 1e-4);
        Check(buf, PqToNitsScalar(pqPw.g), hp.pw, 0.05);

        // Display Peak (Extended sRGB = LinearToSrgbExt(peak / pw))
        float peakEnc = LinearToSrgbExtScalar(hp.peak / hp.pw);
        Vec3 scPk = EncodeScRgb({ peakEnc, peakEnc, peakEnc }, hp.pw);
        Vec3 pqPk = EncodeHdr10Pq({ peakEnc, peakEnc, peakEnc }, hp.pw);
        double wantScPk = hp.peak / 80.0;
        double wantPqPk = NitsToPqScalar(hp.peak);
        sprintf(buf, "scRGB peak (pw=%.0f peak=%.0f)", hp.pw, hp.peak);
        Check(buf, scPk.r, wantScPk, 1e-4);
        Check(buf, ScRgbToNits(scPk).g, hp.peak, 0.02);
        sprintf(buf, "PQ peak (pw=%.0f peak=%.0f)", hp.pw, hp.peak);
        Check(buf, pqPk.r, wantPqPk, 1e-4);
        Check(buf, PqToNitsScalar(pqPk.b), hp.peak, 0.5);
    }

    // EffectivePeak clamping logic (Peak=0 asks display, fallback 400, >= PaperWhite)
    Check("EffectivePeak auto from display",     EffectivePeak(0.0f, 1000.0f, 200.0f), 1000.0, 1e-5);
    Check("EffectivePeak auto fallback 400",     EffectivePeak(0.0f,    0.0f, 200.0f),  400.0, 1e-5);
    Check("EffectivePeak manual override",       EffectivePeak(800.0f, 1000.0f, 200.0f), 800.0, 1e-5);
    Check("EffectivePeak clamped >= PaperWhite", EffectivePeak(150.0f, 1000.0f, 200.0f), 200.0, 1e-5);

    // 5. Triangular IGN dithering distribution & black/white preservation
    {
        double sum = 0.0, sumSq = 0.0;
        int n = 0, centerCnt = 0, edgeCnt = 0;
        bool inRange = true;
        for (int y = 0; y < 128; ++y) {
            for (int x = 0; x < 128; ++x) {
                float t = TriangularIgn(x + 0.5f, y + 0.5f);
                if (t < -1.0001f || t > 1.0001f) inRange = false;
                sum   += t;
                sumSq += (double)t * t;
                if (std::fabs(t) < 0.25f) ++centerCnt;
                if (std::fabs(t) > 0.75f) ++edgeCnt;
                ++n;
            }
        }
        double mean = sum / n;
        double var  = sumSq / n - mean * mean;
        CheckTrue("Triangular IGN strictly in [-1, +1]", inRange);
        Check("Triangular IGN zero mean", mean, 0.0, 0.02);
        Check("Triangular IGN variance ~ 1/6 (TPDF)", var, 1.0 / 6.0, 0.02);
        CheckTrue("Triangular IGN center density > 2.5x edge density", centerCnt > edgeCnt * 2.5);

        // Pure black and pure white must remain untouched
        Vec3 blk = ApplyDitherUnorm({ 0.0f, 0.0f, 0.0f }, 17.5f, 43.5f, 1.0f / 255.0f);
        Vec3 wht = ApplyDitherUnorm({ 1.0f, 1.0f, 1.0f }, 17.5f, 43.5f, 1.0f / 255.0f);
        Check("Dither preserves pure black", blk.r, 0.0, 0.0);
        Check("Dither preserves pure white", wht.r, 1.0, 0.0);

        // 8-bit quantization mean error on a sub-LSB sky gradient value (100.37 / 255)
        float target = 100.37f / 255.0f;
        double qSum = 0.0;
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                Vec3 d = ApplyDitherUnorm({ target, target, target }, x + 0.5f, y + 0.5f, 1.0f / 255.0f);
                qSum += std::floor(d.r * 255.0f + 0.5f) / 255.0f;
            }
        }
        double qMean = qSum / (64.0 * 64.0);
        Check("8-bit dithered mean matches fractional sky value", qMean, target, 0.05 / 255.0);
    }

    // 6. Frame-rate independence across 31, 62, 124, 496, 992, 3968 Hz
    {
        const double rates[] = { 31, 62, 124, 496, 992, 3968 };
        GradeParams g = MakeMirrorsEdgeDefault();
        Curve16 c = MakeSCurve();
        Vec3 refTm  = EvalHdrToneMap({ 3.5f, 0.6f, 0.25f }, g, c, 5.0f);
        Vec3 refSc  = EncodeScRgb(refTm, 200.0f);
        Vec3 refPq  = ApplyDitherUnorm(EncodeHdr10Pq(refTm, 200.0f), 512.5f, 384.5f, 1.0f / 1023.0f);

        for (double hz : rates) {
            // None of the tone-mapping, encoding, or spatial dithering formulas depend on dt or frame index.
            int frames = (int)std::lround(hz / 31.0);
            Vec3 lastSc{}, lastPq{};
            for (int f = 0; f < frames; ++f) {
                Vec3 tm = EvalHdrToneMap({ 3.5f, 0.6f, 0.25f }, g, c, 5.0f);
                lastSc  = EncodeScRgb(tm, 200.0f);
                lastPq  = ApplyDitherUnorm(EncodeHdr10Pq(tm, 200.0f), 512.5f, 384.5f, 1.0f / 1023.0f);
            }
            char buf[96];
            sprintf(buf, "Frame-rate invariance scRGB at %.0f Hz", hz);
            Check(buf, lastSc.r, refSc.r, 0.0);
            sprintf(buf, "Frame-rate invariance HDR10+dither at %.0f Hz", hz);
            Check(buf, lastPq.r, refPq.r, 0.0);
        }
    }

    printf("hdr_test: max below-white diff = %.3e (limit %.3e), %d failures\n",
           worstBelowWhite, kMaxBelowWhiteTol, fails);
    return fails != 0;
}
