// window_area <scene.city> <map_p> <.../starts.tsv from facades> [extra preview cameras]
// Four level 90 degree views per start, plus optional cameras from a route.
// One ray per 5x5 block at 1920x1080. Use full-resolution mask footprints.
#include "world.h"
#include <sstream>
using namespace city;

struct Sample {
    unsigned wall = 0;
    double panes = 0;
};

struct View {
    V eye, forward;
    float fov;
    std::vector<Sample> samples;
};

int wmain(int argc, wchar_t** argv) {
    World w;
    if (argc < 4 || argc > 5 || !w.s.load(argv[1])) return 1;
    std::ifstream file{std::filesystem::path(argv[3])};
    const auto map = std::filesystem::path(argv[2]).string();
    std::vector<View> views;
    std::string line, name;
    V p, d;
    while (std::getline(file, line)) {
        std::istringstream row(line);
        if (row >> name >> p.x >> p.y >> p.z && name == map)
            for (V f : {V{1,0,0}, V{0,1,0}, V{-1,0,0}, V{0,-1,0}}) views.push_back({p,f,90,{}});
    }
    if (argc == 5) {
        std::ifstream route{std::filesystem::path(argv[4])};
        if (!route) return 2;
        while (std::getline(route, line)) {
            std::istringstream row(line);
            float fov;
            if (!(row >> name >> p.x >> p.y >> p.z >> d.x >> d.y >> d.z >> fov)) return 2;
            views.push_back({p,unit(d),fov,{}});
        }
    }
    if (views.empty()) return 2;
    w.build();
    parallel(views.size(), [&](size_t index) {
        View& v = views[index];
        v.samples.resize(w.s.materials.size());
        const V right = unit(cross({0,0,1}, v.forward)), up = cross(v.forward, right);
        const float cone = tanf(v.fov * .00872664626f) / 960;
        for (int y = 0; y < 216; ++y) for (int x = 0; x < 384; ++x) {
            V ray = unit(v.forward + right * ((x-191.5f)*5*cone) + up * ((107.5f-y)*5*cone));
            World::Hit h;
            if (!w.trace(v.eye, ray, h)) continue;
            auto& t = w.tris[h.tri];
            if (fabsf(unit(cross(t.u,t.v)).z) > .25f) continue;
            auto& o = w.s.instances[t.inst];
            auto m = w.s.instanceMaterials[o.firstMaterial + t.sec - w.s.meshes[o.mesh].firstSection];
            if (m >= v.samples.size()) continue;
            ++v.samples[m].wall;
            if (m >= w.s.panes.size() || !(w.s.panes[m].flags & (Pane::Painted | Pane::Boost))) continue;
            float far = sat((h.t * cone - 320) / 320);
            v.samples[m].panes += w.coverage(h, ray, cone, true) * (1 - far*far*(3-2*far));
        }
    });
    printf("%zu views of %s. Material, flags, wall samples, pane samples, peak pane pixels\n", views.size(), map.c_str());
    for (size_t m = 0; m < w.s.materials.size(); ++m) {
        Sample sum;
        double peak = 0;
        for (auto& v : views) {
            auto& s = v.samples[m];
            sum.wall += s.wall;
            sum.panes += s.panes;
            peak = std::max(peak,s.panes);
        }
        auto& material = w.s.materials[m];
        if (sum.wall) printf("%s\t%u\t%u\t%.1f\t%.0f\n", &w.s.names[material.name], material.flags, sum.wall, sum.panes, 25*peak);
    }
}
