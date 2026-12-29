// preview <file.city> <out folder> <width> <height> <samples> [mirror|traced]   reads camera lines "name x y z dx dy dz fov [level parts...]" from stdin and draws them on the processor.
// mirror: every glass house as a full mirror. traced: as the mod will show it, a ray at every pane and the game's cube everywhere else
// Test program only. Writes raw float RGB (linear light, haze included, before the tone curve), instance and material numbers, and distances.
#include "world.h"
#include <chrono>
#include <iostream>
#include <sstream>
using namespace city;
int wmain(int argc, wchar_t** argv) {
    static World w;
    if (argc < 6 || !w.s.load(argv[1])) return printf("cannot read\n"), 1;
    auto t0 = std::chrono::steady_clock::now();
    auto ms = [&] { auto t = std::chrono::steady_clock::now(); double d = std::chrono::duration<double, std::milli>(t - t0).count(); t0 = t; return d; };
    if (auto f = getenv("CITY_FRONT")) w.front = float(atof(f)); // test: which side is the front?
    w.build();
    printf("%zu triangles, tree and textures %.0f ms\n", w.tris.size(), ms());
    const int W = _wtoi(argv[3]), H = _wtoi(argv[4]), N = _wtoi(argv[5]);
    const bool mirror = argc > 6 && !wcscmp(argv[6], L"mirror"), traced = argc > 6 && !wcscmp(argv[6], L"traced");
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
        parallel(H, [&](size_t y) {
            World::parts = some ? there.data() : nullptr;
            for (int x = 0; x < W; ++x) {
                V sum{};
                for (int k = 0; k < N; ++k) {
                    float jx = N == 1 ? .5f : (k % 2 + .5f) / 2, jy = N == 1 ? .5f : (k / 2 + .5f) / std::max(1, N / 2);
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
                    if (traced && h.tri != none && w.pane(h, r, 2 * sx / W)) {
                        auto& t = w.tris[h.tri];
                        V n = unit(cross(t.u, t.v)), p = o + r * h.t, back = r - n * (2 * dot(r, n));
                        World::Hit second;
                        uint32_t other;
                        V seen = w.look(p + back * .5f, back, 2 * sx / W, second, other);
                        const float* scale = w.s.environment[0].cubeScale;
                        if (w.s.environment[0].cubeTexture != none) {
                            auto light = [](V c) { return c.x * .2126f + c.y * .7152f + c.z * .0722f; };
                            auto cut = [&](V c) { return V{sat(c.x * scale[0]), sat(c.y * scale[1]), sat(c.z * scale[2])}; };
                            V f = dot(n, r) > 0 ? n * -1.f : n, side = cross(f, {0, 0, 1});
                            side = dot(side, side) < 1e-6f ? V{1, 0, 0} : unit(side);
                            auto& q = sums[y];
                            ++q.n;
                            q.ray += light(cut(seen));
                            q.white += light(cut(seen)) > .9f;
                            q.plain += light(cut(seen - w.haze(p + back * .5f, back, second.tri != none ? second.t : 65535)));
                            q.cube += light(w.around(w.s.environment[0].cubeTexture, V{dot(back, side), dot(back, cross(f, side)), dot(back, f)}));
                        }
                        seen = {sat(seen.x * scale[0]), sat(seen.y * scale[1]), sat(seen.z * scale[2])};
                        c = w.shade(h, r, 2 * sx / W, m, &seen) + w.haze(o, r, h.t);
                    }
                    sum = sum + c;
                    if (h.tri != none && !k) { ids[2 * (y * W + x)] = w.tris[h.tri].inst; ids[2 * (y * W + x) + 1] = m; depth[y * W + x] = h.t; }
                }
                img[y * W + x] = sum * (1.f / N);
            }
        });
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
