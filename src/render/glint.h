// Softens a cube picture on the sphere, so nothing in it changes faster than over `degrees`. Plain maths, no game and no Direct3D (tests/glint_test.cpp).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <emmintrin.h>
#include <vector>

namespace glint {
struct Colour { float r, g, b; };
inline float ToLinear(float v) { return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f); }
inline float FromLinear(float v) { return v <= .0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - .055f; }

// Direct3D's cube faces: +X -X +Y -Y +Z -Z. u runs right, v runs down, both -1..1.
inline void Direction(int face, float u, float v, float* d) {
    switch (face) {
    case 0: d[0] = 1;  d[1] = -v; d[2] = -u; break;
    case 1: d[0] = -1; d[1] = -v; d[2] = u;  break;
    case 2: d[0] = u;  d[1] = 1;  d[2] = v;  break;
    case 3: d[0] = u;  d[1] = -1; d[2] = -v; break;
    case 4: d[0] = u;  d[1] = -v; d[2] = 1;  break;
    default: d[0] = -u; d[1] = -v; d[2] = -1; break;
    }
    const float k = 1 / std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); d[0] *= k; d[1] *= k; d[2] *= k;
}

// One 4x4 block of DXT1 into a picture `pitch` colours wide.
inline void Dxt1(const uint8_t* block, Colour* out, int pitch) {
    uint16_t c[2]; uint32_t bits; memcpy(c, block, 4); memcpy(&bits, block + 4, 4); Colour p[4];
    for (int i = 0; i < 2; ++i) p[i] = { (c[i] >> 11) / 31.f, (c[i] >> 5 & 63) / 63.f, (c[i] & 31) / 31.f };
    auto mix = [&](float a) { return Colour{ p[0].r + (p[1].r - p[0].r) * a, p[0].g + (p[1].g - p[0].g) * a, p[0].b + (p[1].b - p[0].b) * a }; };
    if (c[0] > c[1]) { p[2] = mix(1 / 3.f); p[3] = mix(2 / 3.f); } else { p[2] = mix(.5f); p[3] = {}; }
    for (int i = 0; i < 16; ++i) out[i / 4 * pitch + i % 4] = p[bits >> 2 * i & 3];
}

class Softener {
public:
    // faces: six pictures of n x n linear colours, one after the other.
    Softener(const Colour* faces, int n, float degrees) : m_c(std::cos(std::clamp(degrees, 1.f, 85.f) * 3.14159265f / 180)) {
        const int count = 6 * n * n, padded = (count + 3) & ~3; for (auto& v : m_v) v.assign(padded, 0.f);
        for (int i = 0; i < count; ++i) {
            const float u = (i % n + .5f) * 2 / n - 1, v = (i / n % n + .5f) * 2 / n - 1, area = 1 / std::pow(1 + u * u + v * v, 1.5f); float d[3]; Direction(i / (n * n), u, v, d);
            const float all[7] = { d[0], d[1], d[2], area, faces[i].r * area, faces[i].g * area, faces[i].b * area }; for (int k = 0; k < 7; ++k) m_v[k][i] = all[k];
        }
    }
    Colour At(const float* d) const {
        const __m128 x = _mm_set1_ps(d[0]), y = _mm_set1_ps(d[1]), z = _mm_set1_ps(d[2]), c = _mm_set1_ps(m_c), zero = _mm_setzero_ps(); __m128 s[4] = { zero, zero, zero, zero };
        for (size_t i = 0; i < m_v[0].size(); i += 4) {
            auto in = [&](int k) { return _mm_loadu_ps(&m_v[k][i]); };
            __m128 w = _mm_max_ps(zero, _mm_sub_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(x, in(0)), _mm_mul_ps(y, in(1))), _mm_mul_ps(z, in(2))), c)); w = _mm_mul_ps(w, w);
            for (int k = 0; k < 4; ++k) s[k] = _mm_add_ps(s[k], _mm_mul_ps(w, in(3 + k)));
        }
        float t[4]; for (int k = 0; k < 4; ++k) { alignas(16) float f[4]; _mm_store_ps(f, s[k]); t[k] = f[0] + f[1] + f[2] + f[3]; }
        return t[0] > 0 ? Colour{ t[1] / t[0], t[2] / t[0], t[3] / t[0] } : Colour{};
    }
    // The outermost points lie exactly on the cube's edges, so neighbouring faces agree there and no seam shows without seamless filtering.
    Colour Texel(int face, int x, int y, int n) const { float d[3]; Direction(face, x * 2.f / (n - 1) - 1, y * 2.f / (n - 1) - 1, d); return At(d); }
private:
    float m_c; std::vector<float> m_v[7];
};
} // namespace glint
