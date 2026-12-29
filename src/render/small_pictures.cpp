// The light on soldiers. Once a second every soldier takes a picture of 16x16 pixels of what lies below it (0xF9E8F0), straight down with an angle of
// 160 degrees and 10 m deep, and the game shrinks it to 2x2 pixels that colour the soldier's light. For these 256 pixels it draws everything around,
// about 600 draw calls on top of the 600 of the real picture, which made that picture 0.1 ms longer. In a flyby with a dozen soldiers 8 of the 57
// slowest pictures were such ones. Now they take half the draw calls and are no longer among the slowest.
//
// Without multisampling a pixel only shows what lies on the line through its centre. So an object whose box none of the 256 lines meets cannot change
// the picture, and is left out before the original looks at it. The pixels stay the same.
#include "../core/core.h"
#include <algorithm>
#include <cmath>
#include <emmintrin.h>
#include <intrin.h>


namespace {
struct Bits { uint32_t* heap; int count, capacity; uint32_t local[4]; uint32_t* Words() { return heap ? heap : local; } };
struct Iterator { uint32_t bit; int word; Bits* used; uint32_t mask; int index, base; };                  // the engine's walk over a list with holes
struct Object { void *info, *proxy; char* component; void* lightEnvironment; float center[3], extent[3], radius, farthest; uint32_t flags[2]; };   // FPrimitiveSceneInfoCompact
static_assert(sizeof(Iterator) == 24 && sizeof(Object) == 0x38 && offsetof(Object, radius) == 0x28 && offsetof(Object, farthest) == 0x2C);

using Next_t = void(__fastcall*)(Iterator*); Next_t g_next = (Next_t)0x403600;
ub::Counter g_pictures, g_left, g_all;                                                                    // the render thread counts, the log reads

// The lines of sight. In Direct3D 9 the centre of pixel i lies at i, not at i + 0.5. A line's direction has the length 1 along the view, so places on it are depths.
struct Lines {
    static constexpr int kMost = 32; static constexpr float kRound = .03f;                                // pixels: the card rounds corners to 1/256
    bool on = false; int w, h; float eye[3], right[3], up[3], ahead[3], org[3], px, py, first, last;
    void Look(const char* view) {
        const float* f = (const float*)view; const float *m = f + 0x14, *p = f + 0x24;                    // the view's own matrix and its projection; the rectangle at 0xB
        w = (int)f[0xB]; h = (int)f[0xC]; on = false;
        if (!(f[0xB] >= 1 && f[0xC] >= 1) || w > kMost || h > kMost || p[11] != 1 || p[15] != 0 || p[8] != 0 || p[9] != 0 || !(p[0] > 0 && p[5] > 0) || !(p[10] > 1 && p[14] < 0)) return;
        for (int i = 0; i < 3; ++i) { eye[i] = f[0x74 + i]; right[i] = m[4 * i]; up[i] = m[4 * i + 1]; ahead[i] = m[4 * i + 2]; org[i] = f[0x20 + i]; }
        px = p[0]; py = p[5]; first = -p[14] / p[10] * .99f; last = p[14] / (1 - p[10]) * 1.01f; on = true;                // what lies nearer or farther is cut off
    }
    // The pixels whose lines may meet a ball at (x, z), seen along one side of the picture. False: none.
    static bool Range(float x, float z, float r, float p, int size, int& from, int& to) {
        from = 0; to = size - 1; if (!(z > r * 1.01f)) return true;                                       // the ball lies around the eye
        const float d = z * z - r * r, s = r * std::sqrt(x * x + d), a = ((x * z - s) / d * p + 1) * .5f * size - kRound, b = ((x * z + s) / d * p + 1) * .5f * size + kRound;
        if (a > from) from = (int)std::ceil(std::min(a, (float)size)); if (b < to) to = (int)std::floor(std::max(b, -1.0f)); return from <= to;
    }
    bool Meet(const Object& o) const {                                                                    // true when in doubt
        const float* c = o.center; const float r = o.radius * 1.001f + .5f;
        const float x = c[0] * right[0] + c[1] * right[1] + c[2] * right[2] + org[0], y = c[0] * up[0] + c[1] * up[1] + c[2] * up[2] + org[1], z = c[0] * ahead[0] + c[1] * ahead[1] + c[2] * ahead[2] + org[2];
        const float all = x + y + z + r; if (!(all - all == 0)) return true;                              // not a number
        if (z + r < first || z - r > last) return false;
        int x0, x1, y0, y1; if (!Range(x, z, r, px, w, x0, x1) || !Range(-y, z, r, py, h, y0, y1)) return false;
        // The box, a little larger than it is, against the lines left. Four at a time.
        const float more = .5f + std::min(last, z + r) * 2 * kRound * (1 / (px * w) + 1 / (py * h)); __m128 lo[3], hi[3];
        for (int i = 0; i < 3; ++i) { const float e = o.extent[i] * 1.001f + more; lo[i] = _mm_set1_ps(c[i] - eye[i] - e); hi[i] = _mm_set1_ps(c[i] - eye[i] + e); }
        const __m128 one = _mm_set1_ps(1); alignas(16) float at[4];
        for (int j = y0; j <= y1; ++j) {
            const float sy = (1 - 2.0f * j / h) / py;
            for (int i = x0; i <= x1; i += 4) {
                for (int k = 0; k < 4; ++k) at[k] = (2.0f * std::min(i + k, x1) / w - 1) / px;
                const __m128 sx = _mm_load_ps(at); __m128 t0 = _mm_set1_ps(first), t1 = _mm_set1_ps(last);
                for (int a = 0; a < 3; ++a) {
                    __m128 d = _mm_add_ps(_mm_mul_ps(sx, _mm_set1_ps(right[a])), _mm_set1_ps(sy * up[a] + ahead[a]));
                    const __m128 flat = _mm_cmplt_ps(_mm_andnot_ps(_mm_set1_ps(-0.0f), d), _mm_set1_ps(1e-6f)); d = _mm_or_ps(_mm_andnot_ps(flat, d), _mm_and_ps(flat, _mm_set1_ps(1e-6f)));
                    const __m128 inv = _mm_div_ps(one, d), p = _mm_mul_ps(lo[a], inv), q = _mm_mul_ps(hi[a], inv);
                    t0 = _mm_max_ps(t0, _mm_min_ps(p, q)); t1 = _mm_min_ps(t1, _mm_max_ps(p, q));
                }
                if (_mm_movemask_ps(_mm_cmpngt_ps(t0, t1))) return true;
            }
        }
        return false;
    }
} g_lines;                                                                                                // of the picture being drawn. Render thread only

// In place of the walk's step before and at the end of the loop at 0xCE3001. `it` lies in the function's stack frame, and so does everything it needs.
void __fastcall NextObject(Iterator* it) {
    char* frame = (char*)it - 0x40; g_next(it); if (!g_lines.on) return;
    char* view = ub::At<char*>(ub::At<char*>(frame, 0x2C), 0x44); const Object* objects = *ub::At<Object**>(frame, 0x3C); Bits& visible = ub::At<Bits>(view, 0x26C);
    const bool only = ub::At<int>(view, 0x248) != 0, perspective = ub::At<float>(view, 0x1DC) > 0; const float* eye = &ub::At<float>(view, 0x1D0); const float scale = ub::At<float>(view, 0x240);
    for (; it->index < it->used->count; it->mask &= ~it->bit, g_next(it)) {
        const Object& o = objects[it->index]; const float x = o.center[0] - eye[0], y = o.center[1] - eye[1], z = o.center[2] - eye[2]; g_all += 1;
        // Too far away or not meant for this view: that is the original's to decide, because then the object keeps its bit.
        if ((perspective && (x * x + y * y + z * z) * scale * scale * .999f > o.farthest * o.farthest) || (only && !(ub::At<uint8_t>(o.component, 0xFC) & 0x20))) return;
        if (ub::Shared().smallPictures != 2 && g_lines.Meet(o)) return;
        visible.Words()[it->index >> 5] &= ~(1u << (it->index & 31)); g_left += 1;                        // what the original does with an object outside the view
    }
}
void __fastcall FirstObject(Iterator* it) {
    const char* renderer = ub::At<char*>((char*)it - 0x40, 0x2C); g_lines.on = false;
    if (ub::Shared().smallPictures && ub::At<int>(renderer, 0x48) == 1 && ub::Global<int>(0x1FFA8BC) <= 1) g_lines.Look(ub::At<char*>(renderer, 0x44));   // one view, no multisampling
    g_pictures += g_lines.on; NextObject(it);
}

void PostTick(float) {
    static double said; static unsigned pictures, left, all; const double now = ub::Now(); if (now - said < (pictures ? 60 : 10)) return; said = now;
    const unsigned l = g_left.Since(left), a = g_all.Since(all); if (const unsigned n = g_pictures.Since(pictures)) ub::Log("small pictures: %u for the light on characters, %u of %u objects left out each", n, l / n, a / n);
}
bool Early() {
    ub::Shared().smallPictures = ub::CfgBool("Render", "FastSmallPictures", true); if (!ub::Shared().smallPictures) return true;
    uint32_t h = 2166136261u; for (uintptr_t at = 0xCE2FCF; at < 0xCE32E8; ++at) h = (h ^ ub::Global<uint8_t>(at)) * 16777619u;        // the whole loop
    if (h != 0xEC35AE58) { ub::Log("SKIP small pictures: unexpected code (%08X)", h); return false; }
    return ub::PatchCall(0xCE32CB, 0x403600, (void*)NextObject, "small pictures: next object") && ub::PatchCall(0xCE3001, 0x403600, (void*)FirstObject, "small pictures: first object");
}
} // namespace
UB_MODULE(smallPictures, "FastSmallPictures", Early, nullptr, nullptr, PostTick);
