// The numbers behind the field of view setting (field_of_view.cpp), without the game, so that tests/fov_test.cpp can check them.
#pragma once
#include <algorithm>
#include <cmath>

namespace fov {
constexpr float kShape = 16.f / 9, kWidest = 1.309f;        // half of 150 degrees, beyond it the edges are only smear
// The horizontal angle that keeps the height of the 16:9 picture on a wider screen. A narrower one keeps the width and gets more height.
inline float Fill(float half, float shape) { return shape > kShape ? std::atan(std::tan(half) * shape / kShape) : half; }
// Tangent of half the wanted angle. Anything that is no angle counts as the original 90 degrees, which gives exactly 1.
inline float Tangent(float degrees) {
    if (!(degrees >= 1) || degrees == 90) return 1;
    return std::tan(std::clamp(degrees, 60.f, 140.f) * .00872664626f);
}
// How much wider the picture gets when the game itself asks for `half` (radians). All of it from 84 degrees on (a ledge narrows the view to 84),
// nothing at 12 (the sniper's scope), and in between without a turn-back, so that a zoom only ever goes one way.
inline float Factor(float half, float wide) {
    const float game = half * 114.591559f;
    return 1 + (wide - 1) * std::clamp((game - 12) / 72, 0.f, 1.f);
}
inline float Widen(float half, float factor) { return std::atan(std::tan(half) * factor); }
inline float Mix(float a, float b, float t) { return a + (b - a) * std::clamp(t, 0.f, 1.f); }
// The nearest plane cuts walls and shoulders at the corners first, and a wider picture has its corners farther out. Keep their distance to the eye.
inline float Corner(float half, float shape) { const float x = std::tan(half), y = x / shape; return std::sqrt(1 + x * x + y * y); }
inline float Nearest(float half, float shown, float shape, float nearest) {
    const float was = Corner(half, kShape), is = Corner(shown, shape);
    return shape > 0 && is > was ? nearest * was / is : nearest;
}

// 0.4 s from one value to the other in real time. A new controller (level, restart) and a black picture start at their value.
struct Fade {
    static constexpr double whole = .4;
    float value = 1; double at = 0; const void* whose = nullptr;
    float To(float goal, const void* owner, double now, bool atOnce = false) {
        const float step = float(std::clamp((now - at) / whole, 0., 1.)); at = now;
        if (owner != whose || atOnce) { whose = owner; return value = goal; }
        return value += std::clamp(goal - value, -step, step);
    }
};
}
