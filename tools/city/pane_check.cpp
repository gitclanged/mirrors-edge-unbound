// pane_check <CookedPC> <file.city> [points per material]
// Does a pane ever get lost? Test program only. Takes random places of every masked material, works the formula out right there (largest textures, random angle, light from shade to
// full sun, black against white cube) and reads the mask as FORMAT.md asks for, with random ray widths. Counts places that change the picture by 5 of 255 or more and get no ray.
// Answer 0: every mask was tested and nothing got lost. 2: something was lost, or could not be tested.
#include "glass.h"
#include "work.h"
#include <random>
using namespace city;
int wmain(int argc, wchar_t** argv) try {
    if (argc < 3) return 1;
    const bool tell = getenv("CITY_TELL") != nullptr;
    const int points = argc > 3 ? _wtoi(argv[3]) : 20000;
    Scene s;
    if (!s.load(argv[2])) return printf("cannot read %ls\n", argv[2]), 1;
    Library lib(argv[1]);
    std::vector<std::unique_ptr<Package>> maps(s.parts.size());
    parallel(maps.size(), [&](size_t i) { maps[i] = std::make_unique<Package>(lib.stems.at(s.parts[i].name)); });
    Materials mats(lib);
    { // the chapter's cube decides what the generic cube stands for
        std::string chapter = s.parts[0].name;
        auto* p = lib.package(chapter);
        for (int k = 1; p && k < int(p->objects.size()); ++k)
            if (p->type(k) == "WorldInfo" && p->objects[k].flags & loaded) p->properties(k, [&](const auto& n, Reader v) { if (n == "CubeMapOverride") { auto [q, id] = lib.resolve(*p, v.i()); mats.chapterCube = {q, id}; } });
    }
    std::map<std::string, std::pair<const Package*, int>> from;
    for (auto& m : maps)
        for (int k = 1; k < int(m->objects.size()); ++k) {
            if (m->type(k) != "StaticMeshComponent") continue;
            Placed q;
            std::string why;
            try {
                if (!readPlaced(*m, k, q, why)) continue;
                for (auto own = meshMaterials(*m, q.mesh); auto& o : own) if (int id = materialOf(q, own, size_t(&o - own.data()))) from.try_emplace(m->path(id), std::pair{m.get(), id});
            } catch (const std::exception&) {}
        }
    std::vector<uint32_t> todo;
    for (uint32_t i = 0; i < s.panes.size(); ++i) if (s.panes[i].kind == Pane::Masked && !(s.panes[i].flags & Pane::Painted)) todo.push_back(i);
    struct Sum { size_t tried = 0, open = 0, worth = 0, lost = 0; int most = 0; std::string name; };
    std::vector<Sum> sum(todo.size());
    parallel(todo.size(), [&](size_t t) {
        const uint32_t i = todo[t];
        auto& o = s.materials[i];
        auto& r = sum[t];
        r.name = &s.names[o.name];
        auto f = from.find(r.name);
        if (f == from.end()) return;
        Baked b;
        b.name = r.name;
        b.from = {f->second.first, f->second.second};
        Materials::Built m;
        if (!mats.read(b, m)) return;
        auto& g = m.g;
        std::mt19937 rnd(i + 1);
        auto real = [&](float a, float c) { return a + (c - a) * float(rnd() & 0xffffff) / 16777216.f; };
        std::vector<Values> val;
        int channel = 0;
        for (auto& n : g.nodes) if (n.op == Graph::Coord) channel = n.channel;
        std::vector<float> u(Materials::block), v(Materials::block);
        const size_t start = size_t(s.panes[i].layer) * Pane::bytes;
        for (int done = 0; done < points; done += Materials::block) {
            const float cosine = real(.05f, 1.f), sine = sqrtf(1 - cosine * cosine), light = powf(2.f, real(-1.7f, 2.3f)), turn = real(0, 6.2831853f), eye[2] = {sine * cosf(turn), sine * sinf(turn)};
            for (auto& e : g.rims) g.nodes[e.node].c[0] = e.base + (1 - e.base) * powf(1 - cosine, e.power);
            for (int e : g.eyes) { auto& n = g.nodes[e >= 0 ? e : -e - 1]; for (int k = 0; k < 2; ++k) n.c[k] = e >= 0 ? eye[k] : -eye[k]; n.c[2] = cosine; }
            for (int k = 0; k < Materials::block; ++k) { u[k] = (real(0, 1) + float(int(rnd() % 41) - 20)) / o.uv[0]; v[k] = (real(0, 1) + float(int(rnd() % 41) - 20)) / o.uv[1]; } // any repeat
            float dark[Materials::block][3], change[Materials::block];
            bool hole[Materials::block];
            for (int pass = 0; pass < 2; ++pass) {
                for (int c : g.cityCubes) for (int k = 0; k < 3; ++k) g.nodes[c].c[k] = float(pass);
                Materials::run(g, channel, u.data(), v.data(), Materials::block, val, 0); // 0 = the largest size of every texture
                for (int k = 0; k < Materials::block; ++k) {
                    if (!pass) hole[k] = o.flags & CutOut && m.take(val, Materials::Built::Holes, 0, k) < m.clip, change[k] = 0;
                    for (int q = 0; q < 3; ++q) {
                        const float x = shown((Materials::lit(m, val, q, k) * light + Materials::good(m.take(val, Materials::Built::Glow, q, k))) * .6f);
                        if (pass) change[k] = std::max(change[k], fabsf(x - dark[k][q]) * 255); else dark[k][q] = x;
                    }
                }
            }
            for (int k = 0; k < Materials::block; ++k) {
                if (hole[k]) continue;
                const float width = powf(2.f, real(-9, 0)); // of a ray in the coordinates of the mask, up to the whole texture
                const int lod = std::clamp(int(ceilf(log2f(width * Pane::size))), Pane::cubeLod, int(Pane::mips) - 1), n = int(Pane::size) >> lod;
                size_t at = start;
                for (int q = 0; q < lod; ++q) at += (size_t(Pane::size) >> q) * (Pane::size >> q);
                // the ray stands for every place of its pixel: the pane may lie anywhere within half a width of its middle
                const float mu = u[k] * o.uv[0] + real(-.5f, .5f) * width, mv = v[k] * o.uv[1] + real(-.5f, .5f) * width;
                const int x = int(floorf(mu * n - .5f)), y = int(floorf(mv * n - .5f));
                const float fx = mu * n - .5f - x, fy = mv * n - .5f - y;
                bool on = false;
                for (int q = 0; q < 4; ++q) on |= (q & 1 ? fx : 1 - fx) * (q >> 1 ? fy : 1 - fy) >= 1 / 256.f && s.paneTexels[at + size_t((((y + (q >> 1)) % n) + n) % n) * n + (((x + (q & 1)) % n) + n) % n] != 0;
                ++r.tried;
                r.open += on;
                if (change[k] >= paneStep) { ++r.worth; if (!on) { if (tell) printf("LOST %s place %.5f %.5f read at %.5f %.5f ray %.4f change %.1f angle %.2f light %.2f\n", r.name.c_str(), u[k] * o.uv[0], v[k] * o.uv[1], mu, mv, width, change[k], cosine, light); ++r.lost; r.most = std::max(r.most, int(change[k] + .5f)); } }
            }
        }
    });
    Sum all;
    size_t untested = 0;
    for (auto& r : sum) {
        all.tried += r.tried; all.open += r.open; all.worth += r.worth; all.lost += r.lost; all.most = std::max(all.most, r.most);
        if (!r.tried) printf("NOT TESTED %s\n", r.name.c_str()), ++untested;
        if (r.lost) printf("%8zu lost of %8zu, greatest change %3d of 255  %s\n", r.lost, r.worth, r.most, r.name.c_str());
    }
    printf("%zu masks, %zu places, %.1f %% worth a ray, %.1f %% get one, lost %zu (%.4f %% of those worth one), greatest change lost %d of 255\n", sum.size(), all.tried, 100. * all.worth / std::max<size_t>(all.tried, 1), 100. * all.open / std::max<size_t>(all.tried, 1), all.lost, 100. * all.lost / std::max<size_t>(all.worth, 1), all.most);
    return all.lost || untested ? 2 : 0;
} catch (const std::exception& e) { return printf("%s\n", e.what()), 1; }
