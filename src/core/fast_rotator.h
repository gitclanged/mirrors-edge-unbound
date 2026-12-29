// Rotation of a 4x4 matrix as Unreal's yaw/pitch/roll integers (65536 = full turn). Three arctangents at once.
#pragma once
#include <emmintrin.h>
#include <cfloat>

namespace ub {
// atan2 of four pairs, error below 3e-7 rad (one rotator unit is 9.6e-5 rad). atan2(0, 0) = 0, signs of zero as in the C library.
inline __m128 Atan2x4(__m128 y, __m128 x) {
    const __m128 sign = _mm_castsi128_ps(_mm_set1_epi32((int)0x80000000)), one = _mm_set1_ps(1);
    __m128 ax = _mm_andnot_ps(sign, x), ay = _mm_andnot_ps(sign, y);
    __m128 a = _mm_div_ps(_mm_min_ps(ax, ay), _mm_max_ps(_mm_max_ps(ax, ay), _mm_set1_ps(FLT_MIN)));
    __m128 big = _mm_cmpgt_ps(a, _mm_set1_ps(0.41421356f));                         // above tan(pi/8) work from pi/4
    __m128 t = _mm_div_ps(_mm_sub_ps(a, one), _mm_add_ps(a, one));
    a = _mm_or_ps(_mm_and_ps(big, t), _mm_andnot_ps(big, a));
    __m128 z = _mm_mul_ps(a, a), p = _mm_set1_ps(8.05374449538e-2f);
    p = _mm_sub_ps(_mm_mul_ps(p, z), _mm_set1_ps(1.38776856032e-1f));
    p = _mm_add_ps(_mm_mul_ps(p, z), _mm_set1_ps(1.99777106478e-1f));
    p = _mm_sub_ps(_mm_mul_ps(p, z), _mm_set1_ps(3.33329491539e-1f));
    __m128 r = _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_mul_ps(p, z), a), a), _mm_and_ps(big, _mm_set1_ps(0.78539816f)));
    __m128 steep = _mm_cmpgt_ps(ay, ax);
    r = _mm_or_ps(_mm_and_ps(steep, _mm_sub_ps(_mm_set1_ps(1.57079633f), r)), _mm_andnot_ps(steep, r));
    __m128 left = _mm_castsi128_ps(_mm_srai_epi32(_mm_castps_si128(x), 31));
    r = _mm_or_ps(_mm_and_ps(left, _mm_sub_ps(_mm_set1_ps(3.14159265f), r)), _mm_andnot_ps(left, r));
    return _mm_or_ps(r, _mm_and_ps(y, sign));
}
// m: rows X, Y, Z axis. out: pitch, yaw, roll. The stock code read sine and cosine of the yaw from a table with 4-unit steps; this uses the axis itself.
inline void MatrixToRotator(const float* m, int* out) {
    float x0 = m[0], x1 = m[1], s = -x1, c = x0;
    if (x0 == 0 && x1 == 0) { s = 0; c = 1; }
    __m128 flat = _mm_sqrt_ss(_mm_set_ss(x0 * x0 + x1 * x1));
    __m128 y = _mm_set_ps(0, s * m[8] + c * m[9], x1, m[2]);
    __m128 x = _mm_set_ps(1, s * m[4] + c * m[5], x0, _mm_cvtss_f32(flat));
    __m128i r = _mm_cvtps_epi32(_mm_mul_ps(Atan2x4(y, x), _mm_set1_ps(10430.378350f)));
    alignas(16) int v[4]; _mm_store_si128((__m128i*)v, r);
    out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
}
}
