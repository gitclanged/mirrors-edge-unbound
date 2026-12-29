// Cloth is the one thing the processor still skins: tarpaulins, flags, curtains. Every frame the render thread moves each of their points with the
// bones, blends it towards where PhysX put it, and works out new tangents from all triangles. The original (0x108EC30) does that one number at a
// time, with calls for every normal and a detour through the old MMX registers. Here the same sums run four points at a time.
//
// Results are the same to the last bit: every sum keeps the original's order of additions, the point loop its rounding (towards zero, set by the
// caller), and the estimate for 1/sqrt comes from the same instruction. Two parts of the function are replaced where it stands, the rest stays: the
// decision whether to skin at all, blend shapes (faces; those take the original loop), torn cloth's triangles, the copy to the graphics card.
// All of it runs on the render thread, as before, and touches nothing that the original does not touch.
#include "../core/core.h"
#include <emmintrin.h>
#include <malloc.h>
#include <cmath>

namespace {
using ub::At; using ub::Global;
struct Chunk { int first; char other[0x18]; const uint16_t* bones; char more[8]; int rigid, soft, influences; };
static_assert(sizeof(Chunk) == 0x34 && offsetof(Chunk, bones) == 0x1C && offsetof(Chunk, rigid) == 0x28);
constexpr int kOut = 44;                                                // a finished point: place, two packed directions, three texture coordinates
ub::Counter g_meshes, g_points, g_cloth, g_time;                        // render thread counts, the log reads. Time in tenths of a microsecond

template<int N> __forceinline __m128 Splat(__m128 v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(N, N, N, N)); }

// Half floats to floats, the way 0x4B6DE0 does it: tiny ones become zero.
__forceinline __m128i Halves(__m128i h) {                               // four of them, zero-extended to 32 bits
    const __m128i exponent = _mm_set1_epi32(0x7C00), body = _mm_and_si128(h, _mm_set1_epi32(0x7FFF)), e = _mm_and_si128(h, exponent);
    const __m128i zero = _mm_cmpeq_epi32(e, _mm_setzero_si128()), large = _mm_cmpeq_epi32(e, exponent), odd = _mm_and_si128(large, _mm_cmpgt_epi32(body, exponent));
    __m128i f = _mm_add_epi32(_mm_slli_epi32(body, 13), _mm_set1_epi32(0x38000000));
    f = _mm_or_si128(f, _mm_or_si128(_mm_and_si128(large, _mm_set1_epi32(0x7F800000)), _mm_and_si128(odd, _mm_set1_epi32(0x400000))));
    return _mm_or_si128(_mm_andnot_si128(zero, f), _mm_slli_epi32(_mm_and_si128(h, _mm_set1_epi32(0x8000)), 16));
}
__forceinline void Coordinates(const char* from, char* to, int sets, bool full) {       // `sets` pairs from the model's point to the finished one
    if (full) { for (int i = 0; i < sets * 2; ++i) At<uint32_t>(to, i * 4) = At<uint32_t>(from, i * 4); return; }
    const __m128i none = _mm_setzero_si128();
    if (sets == 1) { _mm_storel_epi64((__m128i*)to, Halves(_mm_unpacklo_epi16(_mm_cvtsi32_si128(At<int>(from, 0)), none))); return; }
    _mm_storeu_si128((__m128i*)to, Halves(_mm_unpacklo_epi16(_mm_loadl_epi64((const __m128i*)from), none)));
    if (sets == 3) _mm_storel_epi64((__m128i*)(to + 16), Halves(_mm_unpacklo_epi16(_mm_cvtsi32_si128(At<int>(from, 8)), none)));
}

__forceinline void Transform(const char* v, char* out, __m128 r0, __m128 r1, __m128 r2, __m128 r3) {
    const __m128 p = _mm_loadu_ps((const float*)v);
    const __m128 place = _mm_add_ps(_mm_mul_ps(Splat<0>(p), r0), _mm_add_ps(_mm_mul_ps(Splat<1>(p), r1), _mm_add_ps(_mm_mul_ps(Splat<2>(p), r2), r3)));
    const __m128i bytes = _mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i*)(v + 12)), _mm_setzero_si128());
    const __m128 t = _mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_unpacklo_epi16(bytes, _mm_setzero_si128())), Global<__m128>(0x1CBDCE0)), Global<__m128>(0x1CBDD00));
    const __m128 n = _mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_unpackhi_epi16(bytes, _mm_setzero_si128())), Global<__m128>(0x1CBDCF0)), Global<__m128>(0x1CBDD10));
    __m128 x = _mm_add_ps(_mm_mul_ps(Splat<0>(t), r0), _mm_add_ps(_mm_mul_ps(Splat<1>(t), r1), _mm_mul_ps(Splat<2>(t), r2)));
    __m128 z = _mm_add_ps(_mm_mul_ps(Splat<0>(n), r0), _mm_add_ps(_mm_mul_ps(Splat<1>(n), r1), _mm_mul_ps(Splat<2>(n), r2)));
    z = _mm_add_ps(z, _mm_mul_ps(n, Global<__m128>(0x1CBDD30)));        // the fourth number is the mirroring and passes through
    x = _mm_add_ps(_mm_mul_ps(x, Global<__m128>(0x1CBDCC0)), Global<__m128>(0x1CBDCC0)); z = _mm_add_ps(_mm_mul_ps(z, Global<__m128>(0x1CBDCD0)), Global<__m128>(0x1CBDCD0));
    _mm_storeu_ps((float*)out, place);
    const __m128i both = _mm_packs_epi32(_mm_cvtps_epi32(x), _mm_cvtps_epi32(z)); _mm_storel_epi64((__m128i*)(out + 12), _mm_packus_epi16(both, both));
}

// All points of a model with their bones. `frame` is the original's stack frame, `lod` the model. Returns 0 to leave it to the original.
int __cdecl MovePoints(const char* frame, const char* lod) {
    if (At<int>(frame, 0x114)) return 0;                                // blend shapes are active
    const double start = ub::Now(); char* out = At<char*>(frame, 0x34); const char* matrices = At<char*>(frame, 0x30);
    const char* data = At<char*>(lod, 0xB4); const int stride = At<int>(lod, 0xB8), sets = At<int>(lod, 0xAC); const bool full = At<int>(lod, 0xA4) != 0;
    const Chunk* chunks = At<Chunk*>(lod, 0xC);
    for (int k = 0; k < At<int>(lod, 0x10); ++k) {
        const Chunk& c = chunks[k]; const char* v = data + stride * c.first; auto bone = [&](int i) { return (const float*)(matrices + c.bones[(uint8_t)v[0x14 + i]] * 64); };
        for (int i = 0; i < c.rigid; ++i, v += stride, out += kOut) {
            const float* b = bone(0); _mm_prefetch(v + 0x80, _MM_HINT_T0);
            Transform(v, out, _mm_load_ps(b), _mm_load_ps(b + 4), _mm_load_ps(b + 8), _mm_load_ps(b + 12));
            _mm_storeu_si128((__m128i*)(out + 0x14), _mm_setzero_si128()); _mm_storel_epi64((__m128i*)(out + 0x24), _mm_setzero_si128());
            if (sets >= 1 && sets <= 3) Coordinates(v + 0x1C, out + 0x14, sets, full);
        }
        for (int i = 0; i < c.soft; ++i, v += stride, out += kOut) {
            _mm_prefetch(v + 0x80, _MM_HINT_T0);
            const __m128i w4 = _mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(At<int>(v, 0x18)), _mm_setzero_si128()), _mm_setzero_si128());
            const __m128 w = _mm_mul_ps(_mm_cvtepi32_ps(w4), Global<__m128>(0x1CBDD20)); const float* b = bone(0); __m128 s = Splat<0>(w);
            __m128 r0 = _mm_mul_ps(_mm_load_ps(b), s), r1 = _mm_mul_ps(_mm_load_ps(b + 4), s), r2 = _mm_mul_ps(_mm_load_ps(b + 8), s), r3 = _mm_mul_ps(_mm_load_ps(b + 12), s);
            auto more = [&](int j, __m128 f) {
                const float* m = bone(j); r0 = _mm_add_ps(_mm_mul_ps(_mm_load_ps(m), f), r0); r1 = _mm_add_ps(_mm_mul_ps(_mm_load_ps(m + 4), f), r1);
                r2 = _mm_add_ps(_mm_mul_ps(_mm_load_ps(m + 8), f), r2); r3 = _mm_add_ps(_mm_mul_ps(_mm_load_ps(m + 12), f), r3);
            };
            if (c.influences > 1) more(1, Splat<1>(w)); if (c.influences > 2) more(2, Splat<2>(w)); if (c.influences > 3) more(3, Splat<3>(w));
            Transform(v, out, r0, r1, r2, r3);
            Coordinates(v + 0x1C, out + 0x14, 3, full);                 // always three here, like the original
        }
        g_points += c.rigid + c.soft;
    }
    g_meshes += 1; g_time += unsigned((ub::Now() - start) * 1e7);
    return 1;
}

// Four directions or places at once, one register per axis.
struct Vec { __m128 x, y, z; };
struct Matrix {                                                         // the cloth's matrix, only what is used
    __m128 m[4][3], none[3];
    explicit Matrix(const float* f) { for (int r = 0; r < 4; ++r) for (int c = 0; c < 3; ++c) m[r][c] = _mm_set1_ps(f[r * 4 + c]); for (int c = 0; c < 3; ++c) none[c] = _mm_mul_ps(m[3][c], _mm_setzero_ps()); }
    __forceinline Vec Place(const Vec& v) const {
        return { _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(v.y, m[1][0]), _mm_mul_ps(v.z, m[2][0])), _mm_mul_ps(v.x, m[0][0])), m[3][0]),
                 _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(v.x, m[0][1]), _mm_mul_ps(v.y, m[1][1])), _mm_mul_ps(v.z, m[2][1])), m[3][1]),
                 _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(v.x, m[0][2]), _mm_mul_ps(v.y, m[1][2])), _mm_mul_ps(v.z, m[2][2])), m[3][2]) };
    }
    __forceinline Vec UnitDirection(const Vec& v) const {               // length one, or zero when there is no direction
        const __m128 x = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(v.y, m[1][0]), _mm_mul_ps(v.z, m[2][0])), none[0]), _mm_mul_ps(v.x, m[0][0]));
        const __m128 y = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(v.x, m[0][1]), _mm_mul_ps(v.y, m[1][1])), _mm_mul_ps(v.z, m[2][1])), none[1]);
        const __m128 z = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(v.x, m[0][2]), _mm_mul_ps(v.y, m[1][2])), _mm_mul_ps(v.z, m[2][2])), none[2]);
        const __m128 l = _mm_add_ps(_mm_add_ps(_mm_mul_ps(x, x), _mm_mul_ps(z, z)), _mm_mul_ps(y, y)), some = _mm_cmpgt_ps(l, _mm_set1_ps(Global<float>(0x1A9AFB0)));
        const __m128 e = _mm_rsqrt_ps(l), s = _mm_and_ps(_mm_mul_ps(_mm_sub_ps(_mm_set1_ps(3), _mm_mul_ps(_mm_mul_ps(e, l), e)), _mm_mul_ps(e, _mm_set1_ps(0.5f))), some);
        return { _mm_and_ps(_mm_mul_ps(x, s), some), _mm_and_ps(_mm_mul_ps(y, s), some), _mm_and_ps(_mm_mul_ps(z, s), some) };
    }
};
__forceinline Vec Three(__m128 a, __m128 b, __m128 c) {                 // x y z x | y z x y | z x y z
    const __m128 xy = _mm_shuffle_ps(b, c, _MM_SHUFFLE(2, 1, 3, 2)), yz = _mm_shuffle_ps(a, b, _MM_SHUFFLE(1, 0, 2, 1));                       // x2 y2 x3 y3 | y0 z0 y1 z1
    return { _mm_shuffle_ps(a, xy, _MM_SHUFFLE(2, 0, 3, 0)), _mm_shuffle_ps(yz, xy, _MM_SHUFFLE(3, 1, 2, 0)), _mm_shuffle_ps(yz, c, _MM_SHUFFLE(3, 0, 3, 1)) };
}
__forceinline __m128i Pack(const Vec& v) {                              // four directions as four packed ones; the fourth byte is that of a zero
    const __m128 h = _mm_set1_ps(127.5f); auto byte = [&](__m128 f) { return _mm_cvtps_epi32(_mm_add_ps(_mm_mul_ps(f, h), h)); };
    const __m128i b = _mm_packus_epi16(_mm_packs_epi32(byte(v.x), byte(v.y)), _mm_packs_epi32(byte(v.z), byte(_mm_setzero_ps())));
    const __m128i t = _mm_unpacklo_epi8(b, _mm_srli_si128(b, 8)); return _mm_unpacklo_epi8(t, _mm_srli_si128(t, 8));
}

struct Blend { Matrix m; __m128 much; };
// Four cloth points into the finished points v: the place goes `much` of the way to PhysX's, the normal is PhysX's.
__forceinline void Settle(const Blend& b, char* const v[4], Vec place, const Vec& normal) {
    const __m128 fifty = _mm_set1_ps(50.0f); place = b.m.Place({ _mm_mul_ps(place.x, fifty), _mm_mul_ps(place.y, fifty), _mm_mul_ps(place.z, fifty) });    // PhysX counts in metres
    __m128 x = _mm_loadu_ps((float*)v[0]), y = _mm_loadu_ps((float*)v[1]), z = _mm_loadu_ps((float*)v[2]), w = _mm_loadu_ps((float*)v[3]); _MM_TRANSPOSE4_PS(x, y, z, w);
    x = _mm_add_ps(x, _mm_mul_ps(_mm_sub_ps(place.x, x), b.much)); y = _mm_add_ps(y, _mm_mul_ps(_mm_sub_ps(place.y, y), b.much)); z = _mm_add_ps(z, _mm_mul_ps(_mm_sub_ps(place.z, z), b.much));
    alignas(16) uint32_t packed[4]; _mm_store_si128((__m128i*)packed, Pack(b.m.UnitDirection(normal)));
    _MM_TRANSPOSE4_PS(x, y, z, w); const __m128 all[4] = { x, y, z, w };
    for (int i = 0; i < 4; ++i) { _mm_storel_pi((__m64*)v[i], all[i]); _mm_store_ss((float*)(v[i] + 8), _mm_movehl_ps(all[i], all[i])); At<uint32_t>(v[i], 0x10) = packed[i]; }
}

using Determinant = double(__fastcall*)(const float*);
// Four neighbouring finished points: the tangent from the sum over their triangles, at right angles to the normal, and which way round the pair is.
__forceinline void Tangents(const Matrix& m, char* v, const __m128* sums) {
    __m128 a = sums[0], b = sums[1], c = sums[2], d = sums[3]; _MM_TRANSPOSE4_PS(a, b, c, d); const Vec t = m.UnitDirection({ a, b, c });
    const __m128i n = _mm_set_epi32(At<int>(v, 3 * kOut + 0x10), At<int>(v, 2 * kOut + 0x10), At<int>(v, kOut + 0x10), At<int>(v, 0x10)), low = _mm_set1_epi32(255);
    const __m128 k = Global<__m128>(0x1FFC240), one = _mm_sub_ps(_mm_setzero_ps(), Global<__m128>(0x1FFC260));
    const __m128 nx = _mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(n, low)), k), one), ny = _mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(n, 8), low)), k), one);
    const __m128 nz = _mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(n, 16), low)), k), one);
    const __m128 bx = _mm_sub_ps(_mm_mul_ps(t.z, ny), _mm_mul_ps(t.y, nz)), by = _mm_sub_ps(_mm_mul_ps(t.x, nz), _mm_mul_ps(t.z, nx)), bz = _mm_sub_ps(_mm_mul_ps(t.y, nx), _mm_mul_ps(t.x, ny));
    const Vec x = { _mm_sub_ps(_mm_mul_ps(by, nz), _mm_mul_ps(bz, ny)), _mm_sub_ps(_mm_mul_ps(bz, nx), _mm_mul_ps(bx, nz)), _mm_sub_ps(_mm_mul_ps(bx, ny), _mm_mul_ps(by, nx)) };
    alignas(16) uint32_t packed[4]; _mm_store_si128((__m128i*)packed, Pack(x));
    // The original takes the sign of the determinant of (tangent, bitangent, normal). By construction that is the tangent's length squared, so it can only
    // come out negative through rounding, when there is next to no tangent. Then, and only then, its own function decides.
    const int sure = _mm_movemask_ps(_mm_cmpgt_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(x.x, x.x), _mm_mul_ps(x.y, x.y)), _mm_mul_ps(x.z, x.z)), _mm_set1_ps(0.01f)));
    for (int i = 0; i < 4; ++i, v += kOut) {
        At<uint32_t>(v, 0xC) = packed[i]; uint8_t side = 255;
        if (!(sure & 1 << i)) {
            alignas(16) float f[9][4]; const __m128 rows[9] = { x.x, x.y, x.z, bx, by, bz, nx, ny, nz }; for (int j = 0; j < 9; ++j) _mm_store_ps(f[j], rows[j]);
            const float full[16] = { f[0][i], f[1][i], f[2][i], 0, f[3][i], f[4][i], f[5][i], 0, f[6][i], f[7][i], f[8][i], 0, 0, 0, 0, 1 };
            if (((Determinant)0x5A5350)(full) < 0) side = 0;
        }
        At<uint8_t>(v, 0x13) = side;
    }
}

// Cloth that the simulation moves: blend, then tangents. `self` is the mesh object, `lod` the model.
int __cdecl MoveCloth(char* frame, const char* lod) {
    static __m128* sums; static int room;                               // one sum per point, kept between calls. Render thread only
    static const uint32_t expected[4] = { 0x42FF0000, 0x3C008081, 0xFFFFFFFF, 0x3F800000 };                // what the game sets up at its start for packing directions
    for (int i = 0; i < 16; ++i) if (Global<uint32_t>(0x1FFC230 + i * 4) != (i == 11 ? 0 : expected[i / 4])) return 0;
    const int points = At<int>(lod, 0x84); if (points < 0 || points > 1 << 20) return 0;
    if (points + 3 > room) { _aligned_free(sums); room = points + points / 2 + 3; sums = (__m128*)_aligned_malloc(room * sizeof(__m128), 64); if (!sums) { room = 0; return 0; } }
    const double start = ub::Now();
    const char* self = At<char*>(frame, 0x14); const char* mesh = At<char*>(self, 0x24); const char* state = At<char*>(self, 0x40); char* done = At<char*>(frame, 0xA8);
    int count = At<int>(mesh, 0x188); if (At<uint8_t>(mesh, 0x1FC) & 1) count = At<int>(state, At<int>(mesh, 0x16C) ? 0x64 : 0x88);        // it can tear
    const int split = At<int>(mesh, 0x160); const int* map = At<int*>(mesh, 0x15C); const float *places = At<float*>(state, 0x60), *normals = At<float*>(state, 0x6C);
    const Blend blend{ Matrix(&At<float>(state, 0x20)), _mm_set1_ps(At<float>(state, 0x78)) };
    for (int i = 0; i < count;) {
        if (i + 4 <= count && i + 4 <= split) {
            const int a = map[i], b = map[i + 1], c = map[i + 2], d = map[i + 3];
            if (a != b && a != c && a != d && b != c && b != d && c != d) {
                char* const v[4] = { done + a * kOut, done + b * kOut, done + c * kOut, done + d * kOut }; const float *p = places + i * 3, *n = normals + i * 3;
                Settle(blend, v, Three(_mm_loadu_ps(p), _mm_loadu_ps(p + 4), _mm_loadu_ps(p + 8)), Three(_mm_loadu_ps(n), _mm_loadu_ps(n + 4), _mm_loadu_ps(n + 8))); i += 4; continue;
            }
        }
        char* v = done + (i < split ? map[i] : i - split + points) * kOut;
        if (i >= split) {                                               // a point that came from a tear: texture coordinates of the one it was
            const int* parents = At<int*>(state, 0x8C); int j = parents[i]; while (j >= split) j = parents[j];
            const char* from = done + map[j] * kOut; for (int k = 0x14; k < kOut; k += 4) At<uint32_t>(v, k) = At<uint32_t>(from, k);
        }
        const float *p = places + i * 3, *n = normals + i * 3; char* const same[4] = { v, v, v, v };
        Settle(blend, same, { _mm_set1_ps(p[0]), _mm_set1_ps(p[1]), _mm_set1_ps(p[2]) }, { _mm_set1_ps(n[0]), _mm_set1_ps(n[1]), _mm_set1_ps(n[2]) }); ++i;
    }
    memset(sums, 0, (points + 3) * sizeof(__m128));
    // The direction in which the texture runs, for every triangle, added to its three points (0x108A8A0).
    const uint16_t* index = At<uint16_t*>(lod, 0x4C); const __m128 xyz = _mm_castsi128_ps(_mm_set_epi32(0, -1, -1, -1)); const float least = Global<float>(0x1ACD1C0);
    for (int t = 0; t < At<int>(lod, 0x50); t += 3) {
        const int i0 = index[t], i1 = index[t + 1], i2 = index[t + 2]; const char *v0 = done + i0 * kOut, *v1 = done + i1 * kOut, *v2 = done + i2 * kOut;
        const float u0 = At<float>(v0, 0x14), w0 = At<float>(v0, 0x18), du1 = At<float>(v1, 0x14) - u0, dw1 = At<float>(v1, 0x18) - w0;
        const __m128 p0 = _mm_and_ps(_mm_loadu_ps((const float*)v0), xyz), e1 = _mm_sub_ps(_mm_and_ps(_mm_loadu_ps((const float*)v1), xyz), p0); __m128 run;
        if (least > fabsf(dw1) && fabsf(du1) >= least) run = _mm_mul_ps(e1, _mm_set1_ps(1.0f / du1));
        else {
            const float du2 = At<float>(v2, 0x14) - u0, dw2 = At<float>(v2, 0x18) - w0, area = du2 * dw1 - dw2 * du1; if (!(fabsf(area) >= least)) continue;
            const __m128 e2 = _mm_sub_ps(_mm_and_ps(_mm_loadu_ps((const float*)v2), xyz), p0);
            run = _mm_mul_ps(_mm_sub_ps(_mm_mul_ps(e2, _mm_set1_ps(dw1)), _mm_mul_ps(e1, _mm_set1_ps(dw2))), _mm_set1_ps(1.0f / area));
        }
        sums[i0] = _mm_add_ps(sums[i0], run); sums[i1] = _mm_add_ps(sums[i1], run); sums[i2] = _mm_add_ps(sums[i2], run);
    }
    int i = 0; for (; i + 4 <= points; i += 4) Tangents(blend.m, done + i * kOut, sums + i);
    if (i < points) { char rest[4 * kOut] = {}; memcpy(rest, done + i * kOut, (points - i) * kOut); Tangents(blend.m, rest, sums + i); memcpy(done + i * kOut, rest, (points - i) * kOut); }
    g_cloth += count; g_time += unsigned((ub::Now() - start) * 1e7);
    return 1;
}

// Both take over in the middle of the function: EBX is the model, the rest is in the frame. EAX (first) and ECX (second) are live for the original.
void *g_points0, *g_cloth0; const uintptr_t kPointsDone = 0x10902DE, kClothDone = 0x1090C07;
__declspec(naked) void PointsHere() {
    __asm {
        push eax
        lea ecx, [esp+4]
        push ebx
        push ecx
        call MovePoints
        add esp, 8
        test eax, eax
        pop eax
        jz original
        xorps xmm6, xmm6
        jmp dword ptr [kPointsDone]
    original:
        jmp dword ptr [g_points0]
    }
}
__declspec(naked) void ClothHere() {
    __asm {
        push ecx
        lea eax, [esp+4]
        push ebx
        push eax
        call MoveCloth
        add esp, 8
        pop ecx
        test eax, eax
        jz original
        jmp dword ptr [kClothDone]
    original:
        jmp dword ptr [g_cloth0]
    }
}

bool Matches(uintptr_t at, unsigned length, uint32_t expected) {
    uint32_t h = 2166136261u; for (unsigned i = 0; i < length; ++i) h = (h ^ Global<uint8_t>(at + i)) * 16777619u;
    if (h != expected) ub::Log("cloth: unexpected code at %08X (%08X)", (unsigned)at, h);
    return h == expected;
}
void PostTick(float) {
    static double said; static unsigned meshes, points, cloth, time, ticks; ++ticks; const double now = ub::Now(); if (now - said < (meshes ? 60 : 5)) return; said = now;
    const unsigned p = g_points.Since(points), c = g_cloth.Since(cloth), t = g_time.Since(time);
    if (const unsigned n = g_meshes.Since(meshes)) ub::Log("cloth: %.1f meshes per picture, %u points each, %u of them moved by PhysX, %.1f us per picture", double(n) / ticks, p / n, c / n, t * 0.1 / ticks);
    ticks = 0;
}
bool Early() {
    if (!ub::CfgBool("Render", "FastCloth", true)) return true;
    static const struct { uintptr_t at; unsigned length; uint32_t print; } code[] = {
        { 0x108EC30, 0x16AE, 0x480D16D0 }, { 0x10902DE, 0x929, 0x1B6E63AC }, { 0x42CFC0, 0x37, 0x61A958FB }, { 0x6BF570, 0x82, 0x8C6BF6AE }, { 0x108A8A0, 0x1A0, 0x1D7853A1 }, { 0x5A5350, 0x13D, 0xAC97E1F5 }, { 0xBB9690, 0x4B, 0x7BF55EC1 }, { 0xBB96E0, 0x75, 0xE8EFFD43 }, { 0xBB9250, 0x28, 0x8F2CA691 }, { 0x4B6DE0, 0x8E, 0x6EDFB1DC } };
    for (auto& c : code) if (!Matches(c.at, c.length, c.print)) return false;
    return ub::HookFn(0x108ED7C, (void*)PointsHere, &g_points0, "\xB9\x26\x00\x00\x00", 5, "skinned points") && ub::HookFn(0x109034A, (void*)ClothHere, &g_cloth0, "\x8B\x83\x84\x00\x00\x00", 6, "cloth points");
}
} // namespace
UB_MODULE(cloth, "FastCloth", Early, nullptr, nullptr, PostTick);
