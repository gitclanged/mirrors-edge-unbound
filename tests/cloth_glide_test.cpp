// A curtain of 100 vertices swinging, stepped 62 times a second and drawn at several frame rates.
#include "../src/phys/cloth_glide.cpp"
#include <cstdio>
namespace ub {
ModuleReg::ModuleReg(Module*) {}
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
void Log(const char*, ...) {}
bool CfgBool(const char*, const char*, bool def) { return def; }
double Now() { return 0; }
}
int fails, checks;
void Check(const char* what, double hz, double got, double want, double tol) {
    ++checks; if (!(std::fabs(got - want) <= tol)) { ++fails; printf("FAIL %-40s %5.0f Hz  got %10.4f want %10.4f\n", what, hz, got, want); }
}
#include "fail_alloc.h"
int main() {
    for (int i : {0, 1}) {
        Shape s;
        float a[6]{1,2,3}, b[6]{4,5,6};
        Draw(s, a, b, {a,b,1,1,nullptr}, 1);
        const int before = fault::live;
        bool refused = false;
        fault::after = i;
        try { refused = !Draw(s, b, a, {a,b,2,2,nullptr}, 2); } catch (...) {}
        fault::after = -1;
        Check("failed growth keeps old cloth", i, refused && s.component == a && s.count == 1 &&
              s.seen == 1 && s.to[0] == 1 && s.to[3] == 4 && before == fault::live, 1, 0);
        if (refused) Check("can retry", i, !Draw(s, b, a, {a,b,2,2,nullptr}, 3) && s.count == 2, 1, 0);
    }
    constexpr int N = 100; const double step = ub::kStockDt; int component, cloth;
    for (double hz : { 31.0, 62.0, 144.0, 496.0, 992.0, 3968.0 }) {
        Shape s; std::vector<float> pos(N*3), nor(N*3), newest(N*3); double next = 0, worst = 0, most = 0; float last = 0; int moved = 0, frames = 0;
        for (int f = 0; f < (int)hz; ++f) {
            double t = f/hz; while (next <= t) { for (int i = 0; i < N*3; ++i) newest[i] = (float)(100 + i + 50*std::sin(6*next)); next += step; }
            pos = newest; for (int i = 0; i < N*3; ++i) nor[i] = i % 3 == 1;
            Draw(s, &component, &cloth, { pos.data(), nor.data(), N, N, nullptr }, t);
            if (t > 0.2) { ++frames; moved += pos[0] != last; most = std::max(most, std::fabs(pos[0] - last)*hz); worst = std::max(worst, std::fabs(pos[0] - (100 + 50*std::sin(6*t)))); }
            last = pos[0]; Check("normals stay", hz, nor[1], 1, 1e-6);
        }
        Check("moves in every frame", hz, moved, frames, frames*0.03 + 1); Check("never far behind", hz, worst, 0, 300*(2.3/62 + 1/hz));
        if (hz > 400) Check("no frame jumps", hz, most, 300, 60);
    }
    Shape s; float a[6] = { 1, 2, 3, 4, 5, 6 }, n[6] = {}; double t = 1;
    Check("first time as it is", 0, Draw(s, &component, &cloth, { a, n, 2, 2, nullptr }, t), 0, 0);
    Check("asleep: no work", 0, Draw(s, &component, &cloth, { a, n, 2, 2, nullptr }, t += .1), 0, 0);
    float far_[6] = { 1000, 2, 3, 4, 5, 6 }; Check("put elsewhere: at once", 0, Draw(s, &component, &cloth, { far_, n, 2, 2, nullptr }, t += .016), 0, 0); Check("put elsewhere, place", 0, far_[0], 1000, 0);
    // Tearing: vertex 1 comes into use and starts at its parent, vertex 0.
    Shape q; int parents[2] = { 0, 0 }; float b[6] = { 10, 0, 0, 0, 0, 0 }, c[6] = { 20, 0, 0, 22, 0, 0 };
    Draw(q, &component, &cloth, { b, n, 2, 1, parents }, 1); Draw(q, &component, &cloth, { c, n, 2, 2, parents }, 1.016); Check("torn vertex starts at parent", 0, c[3], 10, 1e-4);
    float d[6] = { 20, 0, 0, 22, 0, 0 }; Draw(q, &component, &cloth, { d, n, 2, 2, parents }, 1.1); Check("torn vertex arrives", 0, d[3], 22, 1e-4);
    Shape few[4]; char c5[5];                                                   // five curtains, room for four
    for (int f = 0; f < 10; ++f) for (int i = 0; i < 5; ++i) { Shape* s1 = Find(few, 4, &c5[i], 1 + f*0.016); Check("four keep their places, the fifth goes without", 0, s1 ? s1 - few : -1, i < 4 ? i : -1, 0); if (s1) { s1->component = &c5[i]; s1->seen = 1 + f*0.016; } }
    few[0].seen = few[1].seen = 9; few[3].seen = 9; Check("a place not used for a while is free", 0, Find(few, 4, &c5[4], 9) - few, 2, 0);
    printf("cloth glide: %d checks, %d failures\n", checks, fails); return fails != 0;
}
