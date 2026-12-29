// Curtains, tarps and flags move smoothly between two effects steps (see glide.h).
//
// PhysX writes a cloth's newest vertices into SkeletalMeshComponent.ClothMeshPosData and ClothMeshNormalData. The constructor of the mesh's
// render data (0x108E7C0) copies both for the render thread. Only that copy is changed here, the physics keeps its own numbers.
#include "glide.h"
#include <cmath>
#include <cstring>
#include <vector>

namespace {
constexpr float kJump = 150;                           // a vertex that moves farther than this in one step was put there: no gliding

struct Shape {
    void *component = nullptr, *cloth = nullptr; int count = 0, used = 0;
    std::vector<float> from, to;                       // positions, then normals
    double stepAt = 0, seen = 0; float length = 0; bool moving = false;
};
struct Vertices { float* pos; float* normal; int count, used; const int* parents; };   // used: vertices in use, more after tearing

float Farthest(const float* a, const float* b, int floats) {
    float m = 0; for (int i = 0; i < floats; ++i) m = std::max(m, std::fabs(a[i] - b[i])); return m;
}
// v holds the newest vertices and receives those to draw. Returns false if nothing had to be changed.
bool Draw(Shape& s, void* component, void* cloth, const Vertices& v, double now) {
    static ub::MemoryWarning low;
    if (v.count <= 0 || size_t(v.count) > SIZE_MAX / (6 * sizeof(float))) { low("cloth"); return false; }
    const size_t n = (size_t)v.count * 3, bytes = n * sizeof(float);
    auto Keep = [&] { memcpy(s.to.data(), v.pos, bytes); memcpy(s.to.data() + n, v.normal, bytes); };
    if (s.component != component || s.cloth != cloth || s.count != v.count) {
        if (s.from.capacity() < n * 2 || s.to.capacity() < n * 2) {
            try {
                std::vector<float> from(n * 2), to(n * 2);
                s.from.swap(from); s.to.swap(to);
            } catch (const std::exception&) { low("cloth"); return false; }
        } else { s.from.resize(n * 2); s.to.resize(n * 2); }
        s.component = component; s.cloth = cloth; s.count = v.count; s.used = v.used; s.seen = now;
        Keep(); s.stepAt = now; s.length = (float)ub::kStockDt; s.moving = false; return false;
    }
    s.seen = now;
    if (memcmp(s.to.data(), v.pos, bytes)) {                                 // a new step arrived
        const float shown = s.moving ? glide::Share(now - s.stepAt, s.length) : 1;
        if (shown < 1) for (size_t i = 0; i < n * 2; ++i) s.from[i] += (s.to[i] - s.from[i]) * shown;
        else memcpy(s.from.data(), s.to.data(), bytes * 2);
        for (int i = s.used; i < v.used && i < v.count; ++i) {                // torn: the new vertex starts where its parent is drawn
            int p = v.parents ? v.parents[i] : -1; bool ok = p >= 0 && p < s.used;
            for (int k = 0; k < 3; ++k) { s.from[i*3 + k] = ok ? s.from[p*3 + k] : v.pos[i*3 + k]; s.from[n + i*3 + k] = ok ? s.from[n + p*3 + k] : v.normal[i*3 + k]; }
        }
        s.moving = Farthest(v.pos, s.from.data(), std::min(v.used, v.count) * 3) < kJump;
        s.length = std::min((float)(now - s.stepAt), 1.3f * (float)ub::kStockDt); s.stepAt = now; s.used = v.used; Keep();
    }
    if (!s.moving) return false;
    const float share = glide::Share(now - s.stepAt, s.length);
    if (share >= 1) { s.moving = false; return false; }
    const float *from = s.from.data(), *to = s.to.data();
    for (size_t i = 0; i < n; ++i) v.pos[i] = from[i] + (to[i] - from[i]) * share;
    for (size_t i = 0; i < n; ++i) v.normal[i] = from[n + i] + (to[n + i] - from[n + i]) * share;
    return true;
}

Shape g_shapes[256]; int g_most, g_calls, g_changed;
// Null: every place belongs to a cloth that was drawn a moment ago. This one is then drawn as it is, taking places in turn would stop them all.
Shape* Find(Shape* shapes, int n, void* component, double now) {
    Shape* oldest = shapes;
    for (Shape* s = shapes; s < shapes + n; ++s) { if (s->component == component) return s; if (s->component ? oldest->component && s->seen < oldest->seen : oldest->component != nullptr) oldest = s; }
    return !oldest->component || now - oldest->seen > 0.5 ? oldest : nullptr;
}
using Make_t = void*(__fastcall*)(void*, void*, char*, int, void*); Make_t oMake;
void* __fastcall Make(void* data, void* edx, char* component, int lod, void* bones) {
    void* r = oMake(data, edx, component, lod, bones);
    int count = ub::At<int>(data, 0x64);
    if (count > 0 && ub::At<int>(data, 0x70) == count && ub::At<int>(data, 0x88) > 0) {
        void* mesh = ub::At<void*>(component, 0x1C8);
        bool welded = mesh && ub::At<int>(mesh, 0x16C) > 0;                   // PhysX then counts welded vertices, and never tears them
        Vertices v{ ub::At<float*>(data, 0x60), ub::At<float*>(data, 0x6C), count, welded ? count : ub::At<int>(data, 0x88),
                    !welded && ub::At<int>(data, 0x90) >= count ? ub::At<int*>(data, 0x8C) : nullptr };
        ++g_calls; if (Shape* s = Find(g_shapes, _countof(g_shapes), component, ub::Shared().glideClock)) g_changed += Draw(*s, component, ub::At<void*>(component, 0x35C), v, ub::Shared().glideClock);
        if (count > g_most) { g_most = count; ub::Log("cloth: gliding, largest piece so far %d vertices", count); }
    }
    return r;
}
void PostTick(float) {
    static double said; double now = ub::Now();
    if (now - said > 5) { if (g_calls) ub::Log("cloth: drawn %d times, %d of them between two steps", g_calls, g_changed); said = now; g_calls = g_changed = 0; }
}
bool Early() {
    if (!ub::CfgBool("Physics", "SmoothCloth", true)) return true;
    return ub::HookFn(0x108E7C0, (void*)Make, (void**)&oMake, "\x55\x8B\xEC\x83\xE4\xF0", 6, "cloth render data");
}
} // namespace
UB_MODULE(cloth_glide, "ClothGlide", Early, nullptr, nullptr, PostTick);
