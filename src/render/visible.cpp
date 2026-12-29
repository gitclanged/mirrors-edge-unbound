// Which objects are in the picture? Every frame the render thread goes through all objects of the level, thousands of them, and drops most: too far
// away, or outside the view. The original does that one object at a time in the middle of its largest function (0xCE32F0), through three calls and
// a look into the object's own memory, which is rarely in the cache. Here 32 objects are tested in a row from the scene's compact list, and only
// the ones that are left go through the original code, which looks at them once more and decides as before.
//
// The tests are the original's, in the same order of additions, so the same objects are dropped. An object outside the view loses its bit in the
// view's list at the same moment as in the original: when its turn comes, not before.
#include "../core/core.h"
#include <emmintrin.h>
#include <intrin.h>

namespace {
struct Bits { uint32_t* heap; int count, capacity; uint32_t local[4]; uint32_t* Words() { return heap ? heap : local; } };
struct Iterator { uint32_t bit; int word; Bits* used; uint32_t mask; int index, base; };                  // the engine's walk over a list with holes
struct Object { void *info, *proxy; char* component; void* lightEnvironment; float center[3], extent[3], radius, farthest; uint32_t flags[2]; };   // FPrimitiveSceneInfoCompact
static_assert(sizeof(Iterator) == 24 && sizeof(Object) == 0x38 && offsetof(Object, radius) == 0x28 && offsetof(Object, farthest) == 0x2C);

using Next_t = void(__fastcall*)(Iterator*); Next_t g_next = (Next_t)0x403600;                            // FastDraw may have replaced it, that is fine
struct { int word = -1; uint32_t far_, outside; } g_word;                                                 // verdicts for the 32 objects the walk is in. Render thread only
ub::Counter g_seen, g_dropped, g_pictures;                                                                // the render thread counts, the log reads

// Two comparisons of the original, both false when a number is not one: farther than the object's own limit, farther than the view's limit.
__forceinline float Distance2(const Object& o, const float* from, float scale) {
    float x = o.center[0] - from[0], y = o.center[1] - from[1], z = o.center[2] - from[2];
    return ((x * x + z * z) + y * y) * scale * scale;
}
void Judge(const char* view, const Object* objects, Bits& used, int word) {
    uint32_t left = used.Words()[word], far_ = 0, outside = 0; if (word * 32 + 32 > used.count) left &= (1u << (used.count & 31)) - 1;
    const bool perspective = ub::At<float>(view, 0x1DC) > 0; const float* eye = &ub::At<float>(view, 0x1D0); const float scale = ub::At<float>(view, 0x240), limit = ub::At<float>(view, 0x244);
    const char* actor = ub::At<char*>(view, 0x14); const float* owner = perspective && limit > 0 && actor ? (const float*)(actor + 0xE8) : nullptr;
    const __m128* planes = ub::At<__m128*>(view, 0x1EC); const int count = ub::At<int>(view, 0x1F0);      // four planes at a time: x, y, z, distance
    objects += word * 32;
    for (; left; left &= left - 1) {
        unsigned long i; _BitScanForward(&i, left); const Object& o = objects[i];
        if (perspective && (Distance2(o, eye, scale) > o.farthest * o.farthest || (owner && Distance2(o, owner, scale) > limit))) { far_ |= 1u << i; continue; }
        const __m128 x = _mm_set1_ps(o.center[0]), y = _mm_set1_ps(o.center[1]), z = _mm_set1_ps(o.center[2]), r = _mm_set1_ps(o.radius);
        const __m128* p = planes; int k = 0;
        for (; k < count; k += 4, p += 4) {
            __m128 d = _mm_sub_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(p[1], y), _mm_mul_ps(p[0], x)), _mm_mul_ps(p[2], z)), p[3]);
            if (_mm_movemask_ps(_mm_cmplt_ps(r, d))) break;
        }
        if (k < count) { outside |= 1u << i; _mm_prefetch(o.component + 0x1B4, _MM_HINT_T0); }
    }
    g_word = { word, far_, outside };
}

// In place of the walk's step at the end of the loop. `it` lies in the function's stack frame, and so does everything it needs.
void __fastcall NextObject(Iterator* it) {
    char* frame = (char*)it - 0x3C; char* renderer = ub::At<char*>(frame, 0x14);
    if (ub::At<int>(renderer, 0x48) != 1) return g_next(it);                                              // several views in one picture: the original way
    char* view = ub::At<char*>(renderer, 0x44); const Object* objects = *ub::At<Object**>(frame, 0x38); Bits& used = *it->used; Bits& visible = ub::At<Bits>(view, 0x26C);
    const bool only = ub::At<int>(view, 0x248) != 0;                                                      // the view shows chosen objects only
    for (const int last = (used.count - 1) >> 5; it->word <= last; ++it->word, it->base += 32, it->mask = ~0u) {
        if (g_word.word != it->word) Judge(view, objects, used, it->word);
        uint32_t left = used.Words()[it->word] & it->mask; uint32_t& bits = visible.Words()[it->word]; unsigned dropped = 0;
        for (; left; left &= left - 1) {
            const uint32_t bit = left & (0u - left); unsigned long i; _BitScanForward(&i, left);
            if (it->base + (int)i >= used.count) { left = 0; break; }                                     // cannot happen: bits past the end are kept clear
            if (!(g_word.far_ & bit)) {
                if (!(g_word.outside & bit)) { it->bit = bit; it->index = it->base + (int)i; g_dropped += dropped; return; }
                const char* c = objects[it->base + i].component;
                if (!ub::At<int>(c, 0x1B4) && (!only || ub::At<uint8_t>(c, 0xFC) & 0x20)) bits &= ~bit;
            }
            it->mask &= ~bit; ++dropped;
        }
        g_dropped += dropped;
    }
    it->index = used.count; g_seen += used.count; g_pictures += 1; g_word.word = -1;
}
void __fastcall FirstObject(Iterator* it) { g_word.word = -1; NextObject(it); }

void PostTick(float) {
    static double said; static unsigned seen, dropped, pictures; const double now = ub::Now(); if (now - said < (pictures ? 60 : 5)) return; said = now;
    const unsigned s = g_seen.Since(seen), d = g_dropped.Since(dropped); if (const unsigned n = g_pictures.Since(pictures)) ub::Log("visible: %u objects in the level, %u dropped early per picture", s / n, d / n);
}
bool Matches(uintptr_t at, unsigned length, uint32_t expected) {
    uint32_t h = 2166136261u; for (unsigned i = 0; i < length; ++i) h = (h ^ ub::Global<uint8_t>(at + i)) * 16777619u;
    if (h != expected) ub::Log("visible: unexpected code at %08X (%08X)", (unsigned)at, h);
    return h == expected;
}
bool Early() {
    if (!ub::CfgBool("Render", "FastVisibility", true)) return true;
    // The loop's start and its tests, its end, and the box test must be the ones this was written for.
    if (!Matches(0xCE3A5B, 0x38, 0xF853C688) || !Matches(0xCE3A98, 0x1DA, 0xA1011B51) || !Matches(0xCE4360, 0x73, 0x55A9D3D9) || !Matches(0xCE43D8, 0x11, 0x00269350)
        || !Matches(0x103C970, 0x94, 0x52A56A35)) return false;
    return ub::PatchCall(0xCE43D3, 0x403600, (void*)NextObject, "next object") && ub::PatchCall(0xCE3A93, 0x403600, (void*)FirstObject, "first object");
}
} // namespace
UB_MODULE(visible, "FastVisibility", Early, nullptr, nullptr, PostTick);
