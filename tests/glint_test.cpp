// The softened glint picture: no hard edge anywhere, not at the cube's edges either, same average brightness.
#include "../src/render/glint.h"
#include <cstdio>
using namespace glint;
static int g_bad, g_checks;
static void Check(bool ok, const char* what, double v) { ++g_checks; if (!ok) { ++g_bad; printf("FAIL %s: %g\n", what, v); } }
int main() {
    const uint8_t two[8] = { 0xFF, 0xFF, 0, 0, 0x55, 0x55, 0, 0 }; Colour p[16]; Dxt1(two, p, 4);              // white first colour, two black rows on top
    Check(p[0].r == 0 && p[7].g == 0 && p[8].b == 1 && p[15].r == 1, "DXT1 block", p[8].b);
    const uint8_t cut[8] = { 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xAA, 0xAA }; Dxt1(cut, p, 4); Check(p[0].r == 0 && std::abs(p[15].r - .5f) < 1e-6f, "DXT1 with three colours", p[15].r);
    for (float v = 0; v <= 1; v += .05f) Check(std::abs(FromLinear(ToLinear(v)) - v) < 1e-4f, "sRGB there and back", v);

    constexpr int n = 16; std::vector<Colour> hard(6 * n * n);                                                  // like the game's: diagonal halves on three faces
    for (int f : { 1, 2, 4 }) for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) { const float v = (f == 4 ? x + y < n - 1 : x + y > n - 1) ? .85f : 0.f; hard[f * n * n + y * n + x] = { v, v, v }; }
    for (float degrees : { 20.f, 40.f, 60.f }) {
        const Softener s(hard.data(), n, degrees);
        double sum = 0, area = 0, was = 0; for (int f = 0; f < 6; ++f) for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
            const float u = (x + .5f) * 2 / n - 1, v = (y + .5f) * 2 / n - 1, a = 1 / std::pow(1 + u * u + v * v, 1.5f); float d[3]; Direction(f, u, v, d);
            sum += s.At(d).r * a; was += hard[f * n * n + y * n + x].r * a; area += a;
        }
        Check(std::abs(sum - was) / was < .02, "average brightness", sum / was);
        float most = 0, top = 0, low = 1;                                                                       // walk great circles in steps of one degree
        for (int c = 0; c < 60; ++c) {
            const float t = c * .37f, z = 1 - 2 * (c + .5f) / 60, r = std::sqrt(1 - z * z), a[3] = { r * std::cos(t), r * std::sin(t), z }; float b[3] = { -a[1], a[0], 0 }; const float k = 1 / std::sqrt(b[0] * b[0] + b[1] * b[1]); b[0] *= k; b[1] *= k;
            float last = -1; for (int i = 0; i <= 360; ++i) { const float q = i * 3.14159265f / 180; float d[3]; for (int j = 0; j < 3; ++j) d[j] = a[j] * std::cos(q) + b[j] * std::sin(q); const float v = s.At(d).r; if (last >= 0) most = std::max(most, std::abs(v - last)); last = v; top = std::max(top, v); low = std::min(low, v); }
        }
        Check(most < .85f * 2.5f / degrees, "change per degree", most); Check(top <= .851f && low >= 0, "range", top);
        printf("%2.0f degrees: at most %.3f per degree, brightest %.3f, darkest %.3f\n", degrees, most, top, low);
        auto same = [&](Colour a, Colour b) { return std::abs(a.r - b.r) < 1e-4f; };                            // +Z and -X share an edge, +Z and +Y another
        for (int i = 0; i < 32; ++i) { Check(same(s.Texel(4, 0, i, 32), s.Texel(1, 31, i, 32)), "seam +Z -X", i); Check(same(s.Texel(4, i, 0, 32), s.Texel(2, i, 31, 32)), "seam +Z +Y", i); }
    }
    printf("%d checks, %d failures\n", g_checks, g_bad); return g_bad != 0;
}
