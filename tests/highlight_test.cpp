// The menu's highlight: text over a bar in a picture without an upper limit must look like text over the same bar in the original's 8-bit picture.
#define UB_HIGHLIGHT_TEST
#include "../src/ui/highlight.cpp"
#include <cmath>
#include <cstdio>
#include <limits>
static int fails, checks;
static void Check(bool ok, const char* what) { ++checks; if (!ok) { ++fails; printf("FAIL %s\n", what); } }
static float Shown(float v) { return std::clamp(v, 0.f, 1.f); }
int main() {
    float stock[4] = { 255, 255, 255, 1 }, fixed[4] = { 255, 255, 255, 1 };
    Check(ub::ClampToWhite(fixed) && fixed[0] == 1 && fixed[1] == 1 && fixed[2] == 1 && fixed[3] == 1, "255 becomes white");
    int washedOut = 0;
    for (int i = 0; i <= 100; ++i) {
        const float cover = i / 100.f, original = Shown(stock[0]) * (1 - cover), broken = Shown(stock[0] * (1 - cover)), now = Shown(fixed[0] * (1 - cover));
        Check(std::fabs(now - original) < 1e-6f, "same as the original at every coverage");
        washedOut += broken - original > .5f;
    }
    Check(washedOut > 40, "without the fix half covered pixels are white");
    float normal[4] = { .8f, 0, .25f, .5f }; Check(!ub::ClampToWhite(normal) && normal[0] == .8f && normal[3] == .5f, "normal colours stay");
    float odd[4] = { std::numeric_limits<float>::quiet_NaN(), -3, std::numeric_limits<float>::infinity(), 1 };
    ub::ClampToWhite(odd); Check(odd[0] == 0 && odd[1] == 0 && odd[2] == 1, "odd values like an 8-bit picture");
    printf("%d checks, %d failures\n", checks, fails); return fails != 0;
}
