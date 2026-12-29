// The eye is a child of the root. Smooth the stored pose at the requested time, leaving every read of root motion alone.
#include "../core/core.h"
#include <emmintrin.h>
#include <cmath>

namespace {
using ub::At;
using V = __m128;
struct Track { int pos, np, rot, nr; };
enum { Float96 = 1, Fixed48 = 2, Fixed32 = 4 };
using GetBoneAtom = void(__thiscall*)(void*, float*, int, float, int, int);
auto const Stock = (GetBoneAtom)0xD09400;
std::atomic<bool> smooth;

V Scale(V a, float s) { return _mm_mul_ps(a, _mm_set1_ps(s)); }
float Dot(V a, V b) {
    V p = _mm_mul_ps(a, b);
    V t = _mm_add_ps(p, _mm_movehl_ps(p, p));
    return _mm_cvtss_f32(_mm_add_ss(t, _mm_shuffle_ps(t, t, 0x55)));
}
V Near(V ref, V q) { return Dot(ref, q) < 0 ? _mm_xor_ps(q, _mm_set1_ps(-0.0f)) : q; }

struct Span { int z, a, b, c; float u; };

// Catmull-Rom, limited so that the first Bezier control point stays within one short step of the key.
V Tangent(V l, V r, float ll, float rr, float still) {
    float shorter = ll < rr ? ll : rr;
    if (shorter <= still) return _mm_setzero_ps();
    V m = Scale(_mm_add_ps(l, r), 0.5f);
    float mm = Dot(m, m), limit = 9 * shorter;
    return mm > limit ? Scale(m, std::sqrt(limit / mm)) : m;
}
V Curve(const Span& s, V z, V a, V b, V c, float still) {
    V l = _mm_sub_ps(a, z), d = _mm_sub_ps(b, a), r = _mm_sub_ps(c, b);
    float ll = Dot(l, l), dd = Dot(d, d), rr = Dot(r, r);
    // A step over five times both neighbours can hit the limit on both sides. Keep the original timing of such cuts.
    if (dd > still && dd > 25 * ll && dd > 25 * rr) return _mm_add_ps(a, Scale(d, s.u));
    V m = s.z == s.a && dd > still ? d : Tangent(l, d, ll, dd, still);   // one-sided at an open end
    V n = s.b == s.c && dd > still ? d : Tangent(d, r, dd, rr, still);
    float u = s.u, v = 1 - u;
    V bend = _mm_sub_ps(Scale(_mm_sub_ps(m, d), v), Scale(_mm_sub_ps(n, d), u));
    return _mm_add_ps(a, Scale(_mm_add_ps(d, Scale(bend, v)), u));
}

V XYZ(const uint8_t* p, int i) {
    auto f = (const float*)p + 3 * i;
    return _mm_movelh_ps(_mm_loadl_pi(_mm_setzero_ps(), (const __m64*)f), _mm_load_ss(f + 2));
}
V Packed48(const uint8_t* p, int i) {
    // Start two bytes early (inside the 24-byte header for key zero), never read past the last key.
    __m128i v = _mm_loadl_epi64((const __m128i*)(p + 6 * i - 2));
    v = _mm_unpacklo_epi16(_mm_srli_si128(v, 2), _mm_setzero_si128());
    return Scale(_mm_cvtepi32_ps(_mm_sub_epi32(v, _mm_set1_epi32(32767))), 1.f / 32767);
}
V Packed32(const uint8_t* p, int i) {
    unsigned k = ((const unsigned*)p)[i];
    return _mm_setr_ps((int(k >> 21) - 1023) * (1.f / 1023), (int(k >> 10 & 2047) - 1023) * (1.f / 1023),
                       (int(k & 1023) - 511) * (1.f / 511), 0);
}
template<auto Load>
V Rotation(const uint8_t* p, const Span& s) {
    V x = Load(p, s.z), y = Load(p, s.a), z = Load(p, s.b), w = Load(p, s.c);
    _MM_TRANSPOSE4_PS(x, y, z, w);      // rebuild all four W's together, in the game's subtraction order
    w = _mm_sub_ps(_mm_set1_ps(1), _mm_mul_ps(x, x));
    w = _mm_sub_ps(w, _mm_mul_ps(y, y));
    w = _mm_sqrt_ps(_mm_max_ps(_mm_sub_ps(w, _mm_mul_ps(z, z)), _mm_setzero_ps()));
    _MM_TRANSPOSE4_PS(x, y, z, w);
    z = Near(y, z);
    V q = Curve(s, Near(y, x), y, z, Near(z, w), 1.e-9f);    // about one Fixed48 step
    return Scale(q, 1.f / std::sqrt(Dot(q, q)));
}

void __fastcall Bone(void* seq, void*, float* out, int track, float time, int loop, int raw) {
    auto tracks = At<const Track*>(seq, 0xA4);
    if (!smooth.load(std::memory_order_relaxed) || raw || !tracks)
        return Stock(seq, out, track, time, loop, raw);
    const Track& t = tracks[track];
    int count = t.nr > 1 ? t.nr : t.np, format = At<uint8_t>(seq, 0x89);
    float length = At<float>(seq, 0x50);
    if (count < 2 || (t.np != 1 && t.np != count) || (t.nr != 1 && t.nr != count) ||
        At<uint8_t>(seq, 0x88) || (format != Fixed48 && format != Fixed32 && format != Float96) ||
        !(time > 0 && time < length))
        return Stock(seq, out, track, time, loop, raw);

    int steps = loop ? count : count - 1;
    float pos = float(time * (double(steps) / length));
    int a = int(pos), b = a + 1;
    float u = pos - a;
    // At a key let stock choose the exact bits (including quaternion sign) on either side of float rounding.
    float error = steps * 1.2e-7f;
    if (u <= error || 1 - u <= error) return Stock(seq, out, track, time, loop, raw);
    if (b == count) b = 0;
    Span s{a ? a - 1 : loop ? count - 1 : a, a, b, b + 1 < count ? b + 1 : loop ? 0 : b, u};
    auto data = At<const uint8_t*>(seq, 0xA8);
    auto p = data + t.pos, q = data + t.rot;
    V xyz = t.np == 1 ? XYZ(p, 0) : Curve(s, XYZ(p, s.z), XYZ(p, a), XYZ(p, b), XYZ(p, s.c), 1.e-6f); // 0.001 cm
    _mm_storeu_ps(out + 4, xyz);
    out[7] = 1;
    if (t.nr == 1) {                    // always three floats, no header or normalisation
        _mm_storeu_ps(out, XYZ(q, 0));
        float w2 = 1 - out[0]*out[0] - out[1]*out[1] - out[2]*out[2];
        out[3] = w2 > 0 ? std::sqrt(w2) : 0;
    } else {
        q += 24;
        V rot = format == Fixed48 ? Rotation<Packed48>(q, s) :
                format == Fixed32 ? Rotation<Packed32>(q, s) : Rotation<XYZ>(q, s);
        _mm_storeu_ps(out, rot);
    }
}

bool Early() {
    // PatchCall also allows jumps. This must be a call in the bone index > 0 branch.
    if (ub::Global<uint8_t>(0xD05238) != 0xE8) { ub::Log("SKIP animation: expected call at D05238"); return false; }
    return ub::PatchCall(0xD05238, 0xD09400, (void*)Bone, "non-root animation keys");
}
void Ready() {
    smooth.store(ub::CfgBool("Rate", "SmoothAnimation", true), std::memory_order_relaxed);
    ub::RegisterMenuSetting("Rate", "SmoothAnimation", [](const char* v) { smooth.store(*v != '0', std::memory_order_relaxed); });
}
} // namespace
UB_MODULE(anim_curve, "SmoothAnimation", Early, Ready, nullptr, nullptr);
