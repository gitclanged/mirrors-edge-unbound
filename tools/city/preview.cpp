// preview <file.city> <out folder> <width> <height> <samples> [mirror|traced|flat|previous]   reads camera lines "name x y z dx dy dz fov [level parts...]" from stdin and draws them on the processor.
// mirror: every glass house as a full mirror. traced: CPU approximation, one ray per pane sample and the game's cube elsewhere
// flat: traced with the same light and masks, but a flat normal for checking the warp.
// previous: same city with plain normals, full sharpness and the painted panes left alone.
// No temporal reconstruction on the CPU. Gather rays at 720 lines to approximate the spatial filters.
// Test program only. Writes raw float RGB (linear light, haze included, before the tone curve), instance and material numbers, and distances.
#include <windows.h>
#include "../../src/render/city_shader.h"
#include "world.h"
#include <chrono>
#include <iostream>
#include <sstream>
using namespace city;
static V uneven(V p, V n) {
    if (fabsf(n.x) > fabsf(n.y) ? n.x < 0 : n.y < 0) n = n * -1;
    V side{n.y, -n.x, 0};
    float x = dot(p, side) / UB_PANE_CM, y = p.z / UB_PANE_CM;
    return unit(n + side * ub::city::PaneSlope(x, y) + V{0, 0, ub::city::PaneSlope(y, x)});
}

int wmain(int argc, wchar_t** argv) {
    static World w;
    if (argc < 6 || !w.s.load(argv[1])) return printf("cannot read\n"), 1;
    auto t0 = std::chrono::steady_clock::now();
    auto ms = [&] { auto t = std::chrono::steady_clock::now(); double d = std::chrono::duration<double, std::milli>(t - t0).count(); t0 = t; return d; };
    if (auto f = getenv("CITY_FRONT")) w.front = float(atof(f)); // test: which side is the front?
    w.build();
    printf("%zu triangles, tree and textures %.0f ms\n", w.tris.size(), ms());
    const int W = _wtoi(argv[3]), H = _wtoi(argv[4]), N = _wtoi(argv[5]);
    const bool mirror = argc > 6 && !wcscmp(argv[6], L"mirror");
    const bool flatNormal = argc > 6 && !wcscmp(argv[6], L"flat");
    const bool traced = flatNormal || (argc > 6 && !wcscmp(argv[6], L"traced"));
    const bool previous = argc > 6 && !wcscmp(argv[6], L"previous");
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        std::string name;
        V o, d;
        float fov;
        if (!(in >> name >> o.x >> o.y >> o.z >> d.x >> d.y >> d.z >> fov)) continue;
        d = unit(d);
        std::vector<uint8_t> there(w.s.parts.size(), 0);
        bool some = false;
        for (std::string p; in >> p;) for (size_t i = 0; i < there.size(); ++i) if (p == w.s.parts[i].name) there[i] = some = true;
        if (some) there[0] = 1; // the persistent map
        V right = unit(cross({0, 0, 1}, d)), up = cross(d, right);
        float sx = tanf(fov * .00872664626f), sy = sx * H / W;
        std::vector<V> img(size_t(W) * H);
        std::vector<uint32_t> ids(size_t(W) * H * 2, none);
        std::vector<float> depth(size_t(W) * H);
        struct Sum { double n = 0, ray = 0, plain = 0, cube = 0, white = 0; };
        std::vector<Sum> sums(H); // brightness of the traced picture, without its haze, and of the game's cube at the same places
        // First collect the rays that survive the coarser columns and distance
        // fade. Then reconstruct light without blurring the area mask.
        struct Sample { V c{}; uint32_t tri = none; };
        const int step = std::max(1,(H+360)/720), cols = (W+step-1)/step, rows = (H+step-1)/step;
        std::vector<Sample> samples(size_t(cols)*rows);
        auto filtered = [&](float x, float y, const Tri& tri, V normal, V seen, float spacing, bool far) {
            const int pitch = far ? 2 : 1;
            float u = (x/step-.5f)/pitch, v = (y/step-.5f)/pitch, weight = 0;
            V c{};
            auto spline = [](float z) {
                z = fabsf(z);
                return z < .5f ? .75f-z*z : .5f*(1.5f-z)*(1.5f-z);
            };
            auto middle = [&](float z) { return far ? int(floorf(z+.5f)) : 2*int(floorf(.5f*z))+1; };
            int a = middle(u), b = middle(v);
            for (int j = b-1; j <= b+1; ++j) for (int i = a-1; i <= a+1; ++i) {
                int ix = i*pitch, iy = j*pitch;
                if (ix < 0 || iy < 0 || ix >= cols || iy >= rows) continue;
                auto& s = samples[size_t(iy)*cols+ix];
                if (s.tri == none) continue;
                auto& t = w.tris[s.tri];
                if (t.inst != tri.inst || fabsf(dot(t.a-tri.a,normal)) > .5f ||
                    fabsf(dot(normal,unit(cross(t.u,t.v)))) < .99999f) continue;
                float k = far ? spline(i-u)*spline(j-v)
                              : ub::city::WindowTap(i-u,i,2*spacing)*ub::city::WindowTap(j-v,j,2*spacing-1);
                c = c + s.c*k;
                weight += k;
            }
            if (weight <= .02f) return seen;
            float f = sat((weight-.02f)/.18f);
            return seen + (c*(1/weight)-seen)*(f*f*(3-2*f));
        };
        auto draw = [&](bool gather) {
            parallel(gather ? rows : H, [&](size_t row) {
                const size_t y = gather ? row*step : row;
                World::parts = some ? there.data() : nullptr;
                for (int x = 0; x < W; x += gather ? step : 1) {
                    V sum{};
                    for (int k = 0; k < (gather ? 1 : N); ++k) {
                        float jx = N == 1 ? .5f : (k % 2 + .5f) / 2, jy = N == 1 ? .5f : (k / 2 + .5f) / std::max(1, N / 2);
                        if (gather) jx = jy = step*.5f;
                        V r = unit(d + right * ((2 * (x + jx) / W - 1) * sx) + up * ((1 - 2 * (y + jy) / H) * sy));
                        World::Hit h;
                        uint32_t m = none;
                        V c = w.look(o, r, 2 * sx / W, h, m);
                        if (mirror && h.tri != none && w.s.materials[m].flags & Glass) { // every glass house as a full mirror
                            auto& t = w.tris[h.tri];
                            V n = unit(cross(t.u, t.v)), p = o + r * h.t, back = r - n * (2 * dot(r, n));
                            World::Hit second;
                            uint32_t other;
                            c = w.look(p + back * .5f, back, 2 * sx / W, second, other);
                        }
                        const uint32_t flags = m < w.s.panes.size() ? w.s.panes[m].flags : 0;
                        if (gather && !(flags & Pane::Window)) continue;
                        const bool painted = (flags & Pane::Painted) != 0;
                        const float cone = 2 * sx / W;
                        const float coverage = (traced || (previous && !painted)) && h.tri != none ? w.coverage(h, r, cone) : 0;
                        const float area = painted ? coverage :
                            traced && (flags & Pane::Boost) && h.tri != none ? w.coverage(h, r, cone, true) : 0;
                        if (coverage > 0 || area > 0) {
                            auto& t = w.tris[h.tri];
                            V n = unit(cross(t.u, t.v)), p = o + r * h.t;
                            const float facing = fabsf(dot(n,r)), soft = traced ? ub::city::Softness(h.t, facing, (flags & Pane::Window) != 0) : 0;
                            const bool window = (flags & Pane::Window) != 0;
                            const float spacing = ub::city::RaySpacing(h.t, facing, window, soft);
                            if (gather && ub::city::RayWeight(x/step, int(row), spacing, true) == 0) continue;
                            V normal = traced && !flatNormal && (flags & Pane::Window) && fabsf(n.z) < .2f ? uneven(p,n) : n;
                            V back = r - normal * (2 * dot(r, normal));
                            World::Hit second;
                            uint32_t other;
                            V origin = p + (dot(n,r) > 0 ? n * -.5f : n * .5f);
                            V seen = w.look(origin, back, cone * (1 + 2*soft), second, other);
                            const float* scale = w.s.environment[0].cubeScale;
                            if (area > 0) {
                                if (second.tri == none) {
                                    seen = w.sky(back);
                                    seen = seen * (1/std::max({1.f, seen.x*scale[0], seen.y*scale[1], seen.z*scale[2]}));
                                } else {
                                    V haze = w.haze(origin, back, second.t);
                                    seen = (seen - haze) * V{.40f,.56f,.75f} + haze*.08f;
                                }
                            }
                            if (gather) {
                                samples[row*cols+x/step] = {seen,h.tri};
                                continue;
                            }
                            if (traced && window && spacing > 0) {
                                if (soft < 1) {
                                    V close = filtered(x+jx,y+jy,t,n,seen,spacing,false);
                                    seen = seen + (close-seen)*sat(2*spacing);
                                }
                                if (soft > .72f) {
                                    V away = filtered(x+jx,y+jy,t,n,seen,spacing,true);
                                    seen = seen + (away-seen)*ub::city::FarBlend(soft);
                                }
                            }
                            if (w.s.environment[0].cubeTexture != none) {
                                auto light = [](V c) { return c.x * .2126f + c.y * .7152f + c.z * .0722f; };
                                auto cut = [&](V c) { return V{sat(c.x * scale[0]), sat(c.y * scale[1]), sat(c.z * scale[2])}; };
                                V f = dot(n, r) > 0 ? n * -1.f : n, side = cross(f, {0, 0, 1});
                                side = dot(side, side) < 1e-6f ? V{1, 0, 0} : unit(side);
                                auto& q = sums[y];
                                ++q.n;
                                q.ray += light(cut(seen));
                                q.white += light(cut(seen)) > .9f;
                                q.plain += light(cut(seen - w.haze(origin, back, second.tri != none ? second.t : 65535)));
                                q.cube += light(w.around(w.s.environment[0].cubeTexture, V{dot(back, side), dot(back, cross(f, side)), dot(back, f)}));
                            }
                            seen = {sat(seen.x * scale[0]), sat(seen.y * scale[1]), sat(seen.z * scale[2])};
                            float fade = sat((h.t * cone / (traced && (flags & Pane::Window) ? 8 : 1) - 40) / 40);
                            float weight = 1 - fade*fade*(3-2*fade);
                            const float gain = ub::city::WindowGain(area, facing);
                            const V haze = w.haze(o, r, h.t);
                            if (!painted) {
                                V now = w.shade(h, r, cone, m, &seen) + haze;
                                c = c + (now-c) * sat(weight * (1+gain));
                            }
                            V lit = c - haze;
                            float strength = painted ? weight * gain : sat(weight * (1+gain) - 1);
                            c = c + (seen - lit) * strength;
                        }
                        if (gather) continue;
                        sum = sum + c;
                        if (h.tri != none && !k) { ids[2 * (y * W + x)] = w.tris[h.tri].inst; ids[2 * (y * W + x) + 1] = m; depth[y * W + x] = h.t; }
                    }
                    if (!gather) img[y * W + x] = sum * (1.f / N);
                }
            });
        };
        if (traced) draw(true);
        draw(false);
        auto put = [&](const char* ext, const void* p, size_t n) {
            const auto file = name + ext;
            const auto q = std::filesystem::path(argv[2]) / std::u8string(file.begin(), file.end());
            FILE* f = nullptr;
            if (_wfopen_s(&f, q.c_str(), L"wb") || !f) return;
            fwrite(p, 1, n, f);
            fclose(f);
        };
        put(".rgb", img.data(), img.size() * 12);
        put(".id", ids.data(), ids.size() * 4);
        put(".z", depth.data(), depth.size() * 4);
        Sum all;
        for (auto& q : sums) all.n += q.n, all.ray += q.ray, all.plain += q.plain, all.cube += q.cube, all.white += q.white;
        printf("%s %.0f ms\n", name.c_str(), ms());
        if (all.n > 0) printf("LIGHT %s panes %.3f traced %.3f without haze %.3f cube %.3f white %.3f\n", name.c_str(), all.n / (double(W) * H * N), all.ray / all.n, all.plain / all.n, all.cube / all.n, all.white / all.n);
    }
}
