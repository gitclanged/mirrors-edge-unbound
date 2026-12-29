// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Pictures for the light on characters: whatever lies on the line through a pixel's centre must stay in, and the walk over the objects must still
// give the game the rest in the same order and clear the bit of the ones left out.
#include "game_image.h"
#include "../src/render/small_pictures.cpp"
#include <vector>

static float g_view[0x790 / 4];
static void View(bool down) {                                               // like the game's: 16x16 pixels, 160 degrees, 20 to 1000 units deep
    auto* m = g_view + 0x14; auto* p = g_view + 0x24; memset(g_view, 0, sizeof g_view); g_view[0xB] = g_view[0xC] = 16;
    float z[3] = { 0, 0, -1 }, x[3], y[3]; if (!down) for (auto& v : z) v = game::Uniform(-1, 1);
    auto unit = [](float* v) { const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); for (int i = 0; i < 3; ++i) v[i] /= l; };
    auto cross = [](const float* a, const float* b, float* c) { for (int i = 0; i < 3; ++i) c[i] = a[(i + 1) % 3] * b[(i + 2) % 3] - a[(i + 2) % 3] * b[(i + 1) % 3]; };
    unit(z); float any[3] = { game::Uniform(-1, 1), game::Uniform(-1, 1), .1f }; if (down) { any[0] = 1; any[1] = any[2] = 0; } cross(any, z, x); unit(x); cross(z, x, y);
    for (int i = 0; i < 3; ++i) { m[4 * i] = x[i]; m[4 * i + 1] = y[i]; m[4 * i + 2] = z[i]; g_view[0x74 + i] = game::Uniform(-20000, 20000); }
    for (int k = 0; k < 3; ++k) { const float* a = k == 0 ? x : k == 1 ? y : z; m[12 + k] = -(a[0] * g_view[0x74] + a[1] * g_view[0x75] + a[2] * g_view[0x76]); }
    m[15] = 1; p[0] = p[5] = .1763f; p[10] = 1.0204082f; p[11] = 1; p[14] = -20.408163f; g_view[0x77] = 1; g_view[0x90] = 1;
}
static Object Box() {
    Object o{}; const float size = std::exp(game::Uniform(1, 8)); float d = 0; for (auto& e : o.extent) { e = size * game::Uniform(0, 1); if (game::Random() % 8 == 0) e = 0; d += e * e; } o.radius = std::sqrt(d); o.farthest = 1e18f; return o;
}
int main() {
    game::Load(); long in = 0, looked = 0;
    for (int round = 0; round < 400000; ++round) {                         // a point on a pixel's line, a box around it: must stay in
        if (round % 100 == 0) { View(round % 200 == 0); g_lines.Look((char*)g_view); CHECK(g_lines.on); }
        const float *m = g_view + 0x14, *p = g_view + 0x24, *eye = g_view + 0x74; const float t = game::Uniform(20, 1000), sx = ((game::Random() % 16) / 8.0f - 1) / p[0] * t, sy = (1 - (game::Random() % 16) / 8.0f) / p[5] * t;
        Object o = Box(); for (int i = 0; i < 3; ++i) o.center[i] = eye[i] + sx * m[4 * i] + sy * m[4 * i + 1] + t * m[4 * i + 2] + o.extent[i] * game::Uniform(-1, 1);
        CHECK(g_lines.Meet(o)); ++in;
    }
    long stay = 0; for (int round = 0; round < 200000; ++round) {           // and boxes anywhere around: how many stay, and is one ever left out that a line does meet?
        if (round % 100 == 0) { View(true); g_lines.Look((char*)g_view); }
        const float *m = g_view + 0x14, *p = g_view + 0x24, *eye = g_view + 0x74; Object o = Box(); for (int i = 0; i < 3; ++i) o.center[i] = eye[i] + game::Uniform(-3000, 3000);
        const bool meet = g_lines.Meet(o); stay += meet; ++looked; if (meet) continue;
        for (int j = 0; j < 16; ++j) for (int i = 0; i < 16; ++i) {
            double t0 = 20, t1 = 1000; for (int a = 0; a < 3; ++a) {
                const double d = (double)(i / 8.0f - 1) / p[0] * m[4 * a] + (double)(1 - j / 8.0f) / p[5] * m[4 * a + 1] + m[4 * a + 2], c = (double)o.center[a] - eye[a], e = o.extent[a];
                if (std::fabs(d) < 1e-9) { if (std::fabs(c) > e) t1 = -1; continue; }
                t0 = std::max(t0, std::min((c - e) / d, (c + e) / d)); t1 = std::min(t1, std::max((c - e) / d, (c + e) / d));
            }
            CHECK(t0 > t1);
        }
    }
    Object odd = Box(); odd.center[1] = NAN; CHECK(g_lines.Meet(odd)); odd = Box(); odd.radius = NAN; CHECK(g_lines.Meet(odd));
    g_view[0xB] = 2560; g_lines.Look((char*)g_view); CHECK(!g_lines.on);    // the real picture is not one of these

    // The walk, with the original's own step inside.
    constexpr int kMost = 512; static Object objects[kMost]; static char components[kMost][0x100], scene[8], renderer[0x200], frame[0x100]; static uint32_t used[kMost / 32], seen[kMost / 32];
    *(Object**)scene = objects; ub::At<void*>(renderer, 0x44) = g_view; ub::At<int>(renderer, 0x48) = 1; ub::At<void*>(frame, 0x2C) = renderer; ub::At<void*>(frame, 0x3C) = scene; ub::Global<int>(0x1FFA8BC) = 1;
    long given = 0, dropped = 0;
    for (int round = 0; round < 20000; ++round) {
        View(true); ub::At<int>(g_view, 0x248) = game::Random() % 4 == 0; const int n = game::Random() % kMost; ub::At<int>(renderer, 0x48) = game::Random() % 8 ? 1 : 2; ub::Shared().smallPictures = game::Random() % 8 ? 1 : 0;
        for (int i = 0; i < kMost / 32; ++i) { used[i] = game::Random() | game::Random(); seen[i] = game::Random() | game::Random(); }
        if (n & 31) used[n / 32] &= (1u << (n & 31)) - 1; for (int i = n / 32 + 1; i < kMost / 32; ++i) used[i] = 0; if (!(n & 31) && n < kMost) used[n / 32] = 0;
        for (int i = 0; i < n; ++i) { objects[i] = Box(); objects[i].component = components[i]; components[i][0xFC] = game::Random() & 1 ? 0x20 : 0; for (int a = 0; a < 3; ++a) objects[i].center[a] = g_view[0x74 + a] + game::Uniform(-3000, 3000); if (game::Random() % 4 == 0) objects[i].farthest = game::Uniform(0, 3000); }
        Bits u{ used, n, kMost }, &visible = ub::At<Bits>(g_view, 0x26C); visible = { seen, n, kMost }; uint32_t want[kMost / 32]; memcpy(want, seen, sizeof want);
        const bool on = ub::Shared().smallPictures && ub::At<int>(renderer, 0x48) == 1; g_lines.Look((char*)g_view); std::vector<int> expect, got;
        for (int i = 0; i < n; ++i) if (used[i / 32] >> (i & 31) & 1) {
            const Object& o = objects[i]; const float* e = g_view + 0x74; const float x = o.center[0] - e[0], y = o.center[1] - e[1], z = o.center[2] - e[2];
            const bool original = (x * x + y * y + z * z) * .999f > o.farthest * o.farthest || (ub::At<int>(g_view, 0x248) && !components[i][0xFC]);
            if (!on || original || g_lines.Meet(o)) expect.push_back(i); else want[i / 32] &= ~(1u << (i & 31));
        }
        Iterator& it = ub::At<Iterator>(frame, 0x40); it = { 1, 0, &u, ~0u, 0, 0 };
        for (FirstObject(&it); it.index < u.count; it.mask &= ~it.bit, NextObject(&it)) got.push_back(it.index);
        CHECK(got == expect); CHECK(!memcmp(want, seen, sizeof want)); given += (long)got.size(); dropped += n - (long)got.size();
    }
    printf("small pictures: 0 failures (%ld boxes on a line kept, %.1f%% of boxes around kept, walk %ld given %ld left out)\n", in, 100.0 * stay / looked, given, dropped);
    return 0;
}
