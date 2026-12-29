// Offline test: smoothing must follow the 62 Hz stock curve at every frame rate, and slow turns must not stall.
#include "../src/rate/interp.cpp"
#include <cstdio>
#include <cstdlib>
namespace ub {                                              // the test needs no hooks
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
ModuleReg::ModuleReg(Module*) {}
}
static float StockF(float c, float t, float dt, float s) { float a = s * dt; a = a < 0 ? 0 : a > 1 ? 1 : a; return c + (t - c) * a; }
static int fails;
static void Check(const char* what, double hz, double got, double want, double tol) {
    bool ok = std::fabs(got - want) <= tol; if (!ok) ++fails;
    printf("%-4s %-34s %6.0f Hz  got %10.3f  62 Hz stock %10.3f\n", ok ? "ok" : "FAIL", what, hz, got, want);
}
int main() {
    const double rates[] = { 31, 62, 124, 496, 992, 3968 };  // multiples of 62, so every rate lands on the same moment
    const float speeds[] = { 0.5f, 4, 10, 40, 100 };
    for (float sp : speeds) {
        float want = 0; int stock = 20;                       // 20 stock ticks = 0.32 s
        for (int i = 0; i < stock; ++i) want = StockF(want, 1000, (float)ub::kStockDt, sp);
        for (double hz : rates) {
            float c = 0, dt = (float)(1 / hz); int n = (int)std::lround(stock * hz / 62);
            for (int i = 0; i < n; ++i) c = FInterp(c, 1000, dt, sp);
            char b[64]; sprintf(b, "FInterpTo speed %g", sp); Check(b, hz, c, want, 1.0);
        }
    }
    for (double hz : rates) {                                 // a small turn has to finish
        int c[3] = { 0, 65500, 0 }, t[3] = { 60, 40, -30 }; float dt = (float)(1 / hz);
        for (int i = 0; i < (int)(3 * hz); ++i) RInterp(c, c, t, dt, 4);
        Check("RInterpTo reaches 60", hz, c[0], 60, 1); Check("RInterpTo wraps to 40", hz, Wrap(c[1]), 40, 1); Check("RInterpTo reaches -30", hz, c[2], -30, 1);
    }
    for (double hz : rates) {                                 // turning at 300 units per second for 2 s
        int sum = 0; for (int i = 0; i < (int)(2 * hz); ++i) sum += Round(300 / hz);
        Check("slow turn, 300 units/s for 2 s", hz, sum, 600, 2);
    }
    printf("%d failures\n", fails); return fails != 0;
}
