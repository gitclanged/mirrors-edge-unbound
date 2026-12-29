#pragma once
#include <algorithm>
#include <cmath>

namespace city {
struct V {
    float x = 0, y = 0, z = 0;
    V operator+(V b) const { return {x + b.x, y + b.y, z + b.z}; }
    V operator-(V b) const { return {x - b.x, y - b.y, z - b.z}; }
    V operator*(float s) const { return {x * s, y * s, z * s}; }
    V operator*(V b) const { return {x * b.x, y * b.y, z * b.z}; }
};
struct UV {
    float x = 0, y = 0;
    UV operator-(UV b) const { return {x - b.x, y - b.y}; }
};
inline float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(V a) { return sqrtf(dot(a, a)); }
inline V unit(V a) { return a * (1 / std::max(length(a), 1e-12f)); }
inline float sat(float x) { return std::clamp(x, 0.f, 1.f); }
inline float toLinear(float c) { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
inline float toGamma(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1 / 2.4f) - 0.055f; }
} // namespace city
