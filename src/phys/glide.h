// Movement of visual-only physics (broken glass, cloth) between two effects steps.
//
// Effects are computed 62 times a second. At 500 frames a second everything would stand still for 8 frames and then jump, so each piece moves
// from where it is drawn now to its newest place. That takes a little longer than a step, so a late step never stops the movement.
// Nothing that the player's input controls uses this.
#pragma once
#include "../core/core.h"
#include <algorithm>

namespace glide {
constexpr float kLonger = 1.15f;

inline float Share(double sinceStep, float stepLength) {
    float len = std::clamp(stepLength, 0.001f, 3 * (float)ub::kStockDt) * kLonger;
    return std::clamp((float)sinceStep / len, 0.0f, 1.0f);
}
template<int N> inline void Move(const float* from, const float* to, float share, float* out) {
    for (int i = 0; i < N; ++i) out[i] = from[i] + (to[i] - from[i]) * share;
}
}
