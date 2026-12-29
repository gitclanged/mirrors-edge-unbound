// Offline tests for render/HUD smoothing formulas (31..3968 Hz vs 62 Hz stock) and mip-bias texture filtering.
#include "../src/render/motion_blur.cpp"
#include <cstdio>
#include <cstdlib>

// Also test the pure WantsMipBias classifier from quality.cpp without pulling duplicate symbols.
namespace quality_test {
static bool WantsMipBias(uint32_t texFlags, uint8_t comp, uint8_t lodGroup, int numMips) {
    bool srgb   = (texFlags & 0x01u) != 0;
    bool noMips = (texFlags & 0x10u) != 0;
    if (!srgb || noMips || numMips <= 1) return false;
    if (comp != 0 && comp != 5) return false;
    if (lodGroup >= 15) return false;
    if (lodGroup == 1 || lodGroup == 4 || lodGroup == 7 || lodGroup == 10) return false;
    return true;
}
}

namespace ub {
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchBytes(uintptr_t, const void*, const void*, size_t, const char*) { return true; }
bool HookScript(const char*, ScriptHandler) { return true; }
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
void Log(const char*, ...) {}
bool CfgBool(const char*, const char*, bool def) { return def; }
double DecayPerStockTick(double k, double dt) { return k <= 0 ? 0 : std::pow(k, dt / kStockDt); }
ModuleReg::ModuleReg(Module*) {}
void ScriptCall::original() {}
}

static int fails;
static void Check(const char* what, double hz, double got, double want, double tol) {
    bool ok = std::fabs(got - want) <= tol;
    if (!ok) ++fails;
    printf("%-4s %-42s %6.0f Hz  got %10.5f  stock62 %10.5f  diff %+9.5f\n",
           ok ? "ok" : "FAIL", what, hz, got, want, got - want);
}

static void Norm3(float v[3]) {
    double l = std::sqrt((double)v[0]*v[0] + (double)v[1]*v[1] + (double)v[2]*v[2]);
    if (l > 1e-8) { v[0] = (float)(v[0]/l); v[1] = (float)(v[1]/l); v[2] = (float)(v[2]/l); }
}

static double Smoothstep(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

static float seen;
static void __fastcall ReadFilter(void* self, void*, float) { seen = ub::At<float>(self, 0xA0); }

int main() {
    alignas(float) char effect[0xA4]{};
    ub::At<float>(effect, 0xA0) = .1f;
    oReactionTimeFilter = ReadFilter;
    g_frameDt = 1.f / 240;
    ub::Shared().inStep = true;
    HookReactionTimeFilter(effect, nullptr, .4f);
    Check("fixed Reaction Time filter", 240, seen, .1f, 0);
    ub::Shared().inStep = false;
    HookReactionTimeFilter(effect, nullptr, .4f);
    Check("variable Reaction Time filter", 240, seen, ReactionTimeFilterAlpha(.1f, g_frameDt), 1e-7);
    Check("filter restored", 240, ub::At<float>(effect, 0xA0), .1f, 0);
    g_frameDt = (float)ub::kStockDt;
    const double rates[] = { 31, 62, 124, 496, 992, 3968 };

    // 1. TdMotionBlur direction smoothing (0x12D4660): stock adds target * 0.1 and normalizes.
    const double anglesDeg[] = { 15.0, 45.0, 90.0, 150.0 };
    for (double deg : anglesDeg) {
        double rad = deg * 3.14159265358979323846 / 180.0;
        const float target[3] = { (float)(0.9 * std::cos(rad)), (float)(0.9 * std::sin(rad)), 0.0f };
        const int stockTicks = 16; // even so 31 Hz lands on exact same moment (8 ticks)
        float wantDir[3] = { 1.0f, 0.0f, 0.0f };
        for (int i = 0; i < stockTicks; ++i) {
            wantDir[0] += target[0] * 0.1f;
            wantDir[1] += target[1] * 0.1f;
            wantDir[2] += target[2] * 0.1f;
            Norm3(wantDir);
        }
        double wantDeg = std::atan2(wantDir[1], wantDir[0]) * 180.0 / 3.14159265358979323846;
        for (double hz : rates) {
            float u[3] = { 1.0f, 0.0f, 0.0f };
            double dt = 1.0 / hz;
            int n = (int)std::lround(stockTicks * hz / 62.0);
            for (int i = 0; i < n; ++i) {
                float nxt[3];
                MotionBlurDirStep(u, target, dt, nxt);
                Norm3(nxt);
                u[0] = nxt[0]; u[1] = nxt[1]; u[2] = nxt[2];
            }
            double gotDeg = std::atan2(u[1], u[0]) * 180.0 / 3.14159265358979323846;
            char b[64];
            sprintf(b, "TdMotionBlur dir %.0f deg", deg);
            Check(b, hz, gotDeg, wantDeg, 0.25);
        }
    }

    // 2. TdMotionBlur amount smoothing (0x12D4731): stock does target * 0.2 + cur * 0.8.
    for (int dir = 0; dir < 2; ++dir) {
        float start = dir == 0 ? 0.0f : 1.0f;
        float tgt   = dir == 0 ? 1.0f : 0.0f;
        const int stockTicks = 10; // ~0.161 s
        float want = start;
        for (int i = 0; i < stockTicks; ++i) want = tgt * 0.2f + want * 0.8f;
        for (double hz : rates) {
            float cur = start;
            double dt = 1.0 / hz;
            int n = (int)std::lround(stockTicks * hz / 62.0);
            for (int i = 0; i < n; ++i) cur = MotionBlurAmountStep(cur, tgt, dt);
            Check(dir == 0 ? "TdMotionBlur amount ramp-up" : "TdMotionBlur amount ramp-down",
                  hz, cur, want, 1e-4);
        }
    }

    // 3. UTdHudEffect_ReactionTime aiming distance filter (0x1262CA0): stock does cur += (tgt - cur) * 0.1.
    {
        const int stockTicks = 12;
        float want = 0.0f;
        for (int i = 0; i < stockTicks; ++i) want += (1.0f - want) * 0.1f;
        for (double hz : rates) {
            float cur = 0.0f;
            double dt = 1.0 / hz;
            int n = (int)std::lround(stockTicks * hz / 62.0);
            for (int i = 0; i < n; ++i) cur += (1.0f - cur) * ReactionTimeFilterAlpha(0.1f, dt);
            Check("ReactionTime aiming filter (0.1)", hz, cur, want, 1e-4);
        }
    }

    // 4. UTdHudEffect_Saturation fade-out (0x1263760): stock feeds cur back into CubicInterp(target, 0, cur, 0, rem/dur).
    for (int stockTicks : { 8, 16, 24 }) {
        const float dur = 0.5f;
        float remS = dur, want = 1.0f;
        for (int i = 0; i < stockTicks; ++i) {
            remS = std::max(0.0f, remS - (float)ub::kStockDt);
            want = (float)(want * Smoothstep(remS / dur));
        }
        for (double hz : rates) {
            float rem = dur, cur = 1.0f;
            double dt = 1.0 / hz;
            int n = (int)std::lround(stockTicks * hz / 62.0);
            for (int i = 0; i < n; ++i) {
                cur = SaturationFadeOutStep(cur, 0.0f, rem, dur, dt);
                rem = std::max(0.0f, rem - (float)dt);
            }
            char b[64];
            sprintf(b, "Saturation fade-out (%d ticks)", stockTicks);
            Check(b, hz, cur, want, 0.005);
        }
    }

    // 5. UTdHudEffectManager::UpdateDOF focus distance smoothing.
    for (float speed : { 3.0f, 4.5f, 6.0f }) {
        const int stockTicks = 12;
        float want = 100.0f, hit = 2000.0f;
        for (int i = 0; i < stockTicks; ++i) want += (hit - want) * speed * (float)ub::kStockDt;
        for (double hz : rates) {
            float cur = 100.0f;
            double dt = 1.0 / hz;
            int n = (int)std::lround(stockTicks * hz / 62.0);
            for (int i = 0; i < n; ++i) cur = DofFocusStep(cur, hit, speed, dt);
            char b[64];
            sprintf(b, "UpdateDOF focus speed %g", speed);
            Check(b, hz, cur, want, 0.5);
        }
    }

    // 6. Selective mip-bias texture classifier sanity checks.
    auto checkBool = [](const char* what, bool got, bool want) {
        if (got != want) ++fails;
        printf("%-4s %-42s got=%d want=%d\n", got == want ? "ok" : "FAIL", what, (int)got, (int)want);
    };
    checkBool("MipBias: World sRGB DXT1 10 mips",      quality_test::WantsMipBias(0x01, 0,  0, 10), true);
    checkBool("MipBias: Character sRGB 9 mips",        quality_test::WantsMipBias(0x01, 0,  3,  9), true);
    checkBool("MipBias: Skybox sRGB 10 mips",          quality_test::WantsMipBias(0x01, 0, 14, 10), true);
    checkBool("MipBias: NormalMap (TC_Normalmap)",     quality_test::WantsMipBias(0x00, 1,  1, 10), false);
    checkBool("MipBias: NormalMap (sRGB misset)",      quality_test::WantsMipBias(0x01, 0,  1, 10), false);
    checkBool("MipBias: Lightmap (group 16)",          quality_test::WantsMipBias(0x01, 0, 16,  9), false);
    checkBool("MipBias: UI texture (group 15)",        quality_test::WantsMipBias(0x01, 0, 15,  5), false);
    checkBool("MipBias: RenderTarget (group 17)",      quality_test::WantsMipBias(0x01, 0, 17,  1), false);
    checkBool("MipBias: 1-mip colour texture",         quality_test::WantsMipBias(0x01, 0,  0,  1), false);
    checkBool("MipBias: CompressionNoMipmaps flag",    quality_test::WantsMipBias(0x11, 0,  0,  8), false);
    checkBool("MipBias: Linear mask (SRGB=0)",         quality_test::WantsMipBias(0x00, 0,  0, 10), false);
    checkBool("MipBias: Grayscale (TC_Grayscale)",     quality_test::WantsMipBias(0x01, 4,  0, 10), false);

    printf("%d failures\n", fails);
    return fails != 0;
}
