// The numbers of the field of view setting: the original stays exact, the scope keeps its zoom, nothing turns back on the way.
#include "../src/render/field_of_view.h"
#include <cassert>
#include <cstdio>
#include <limits>

int main() {
    using namespace fov;
    const float rad = .00872664626f;    // degrees of the whole angle to radians of the half
    auto shown = [&](float game, float user) { const float h = game * rad; return Widen(h, Factor(h, Tangent(user))) / rad; };
    auto near_ = [](float a, float b, float by) { return std::fabs(a - b) < by; };

    assert(Tangent(90) == 1 && Factor(90 * rad, 1) == 1);                                   // exactly the original
    for (float bad : {0.f, -5.f, std::numeric_limits<float>::quiet_NaN()}) assert(Tangent(bad) == 1);
    assert(Tangent(10) == Tangent(60) && Tangent(500) == Tangent(140));
    for (float user = 60; user <= 140; user += 1) {
        assert(near_(shown(90, user), user, .01f));
        assert(near_(shown(12, user), 12, .01f));                                           // the scope
        float last = 0;
        for (float game = 5; game <= 120; game += .25f) { const float s = shown(game, user); assert(s > last && s < 170); last = s; }
        assert(user >= 90 ? shown(70, user) >= 70 : shown(70, user) <= 70);
    }
    assert(near_(shown(84, 110), 104.3f, .2f) && near_(shown(70, 110), 86.6f, .3f));

    const float h = 45 * .0174532925f, w = 55 * .0174532925f, shape = 1.7778f;              // 90 and 110
    const float n = Nearest(h, w, shape, 10);
    assert(near_(n, 7.92f, .02f) && near_(n * Corner(w, shape), 10 * Corner(h, shape), .001f));
    assert(Nearest(h, h, shape, 10) == 10 && Nearest(w, h, shape, 10) == 10 && Nearest(h, w, 0, 10) == 10);

    const auto vertical = [&](float half, float shape) { return std::atan(std::tan(half) / shape); };
    for (float shape : {64.f / 27, 43.f / 18, 32.f / 9}) assert(near_(vertical(Fill(h, shape), shape), vertical(h, kShape), 1e-5f) && Fill(h, shape) > h);
    for (float shape : {1.6f, 4.f / 3, 1.25f}) assert(Fill(h, shape) == h && vertical(h, shape) > vertical(h, kShape));
    assert(near_(Fill(h, 43.f / 18) / rad, 106.7f, .1f) && near_(Fill(h, 32.f / 9) / rad, 126.9f, .1f));

    // A 4:3 picture is higher, so its corners are farther out although its width stays. 16:9 at the game's own angle changes nothing.
    assert(Nearest(h, h, 4.f / 3, 10) < 10 && near_(Nearest(h, h, 4.f / 3, 10) * Corner(h, 4.f / 3), 10 * Corner(h, kShape), 1e-4f));
    // The street must count as seen up to the corners of the picture (field_of_view.cpp, InView).
    assert(1 / Corner(h, kShape) < std::cos(h) && 1 / Corner(w, kShape) < 1 / Corner(h, kShape));

    int a, b; Fade f;
    assert(f.To(0, &a, 100) == 0);                                                          // a new controller starts at its value
    assert(near_(f.To(1, &a, 100.1), .25f, .001f) && near_(f.To(1, &a, 100.2), .5f, .001f));
    assert(near_(f.To(0, &a, 100.3), .25f, .001f) && f.To(0, &a, 105) == 0);
    assert(f.To(1, &b, 105.001) == 1 && f.To(1, &b, 105) == 1);                             // a clock that stands still does nothing
    assert(f.To(0, &b, 105) == 1 && f.To(0, &b, 105, true) == 0 && f.To(1, &b, 105, true) == 1);
    assert(Mix(0, 1, 2) == 1 && Mix(1, 0, -1) == 1 && Mix(0, 1, .25f) == .25f);
    puts("field of view: ok");
}
