// Walls and floors that the level's author built into the level itself (BSP) instead of placing a mesh: most rooms, some roofs.
// The level's Model holds the corners as the game draws them, each ModelComponent says which faces share a material and a light map.
#pragma once
#include "level.h"
#include <map>

namespace city {
struct Built {
    MeshData mesh; // one section, places in the world
    Light light;
    int material = 0;
};

struct Model {
    struct Node { V normal; int first, count; };
    struct Corner { V at; UV uv, light; };
    std::vector<Node> nodes;
    std::vector<Corner> corners;
};
inline Model readModel(const Package& pkg, int id) {
    Model m;
    auto r = pkg.properties(id, [](const auto&, Reader) {});
    auto array = [&](int size) { const int s = r.i(), n = r.count(1 << 22); check(!n || s == size); return Reader{r.take(size_t(s) * n)}; };
    r.take(28); // bounds
    array(12); // vectors
    array(12); // points
    for (Reader q = array(64); !q.bytes.empty();) {
        Model::Node n;
        n.normal = q.get<V>();
        q.take(12); // distance, corners in the editor's list, surface
        n.first = q.i();
        q.take(24); // component, its element, neighbours, collision
        n.count = int(q.get<uint32_t>() >> 16 & 255);
        q.take(8);
        m.nodes.push_back(n);
    }
    r.i();
    r.take(56 * size_t(r.count(1 << 20))); // surfaces
    array(24); // corners in the editor's list
    r.i();
    r.take(24 * size_t(r.count(64))); // zones
    r.i();
    array(4); // hulls
    array(4); // leaves
    r.take(8);
    array(4); // portals
    array(16); // edges
    r.i();
    for (Reader q = array(36); !q.bytes.empty();) {
        Model::Corner c;
        c.at = q.get<V>();
        q.take(8); // tangents
        c.uv = q.get<UV>();
        c.light = q.get<UV>();
        m.corners.push_back(c);
    }
    check(r.bytes.empty());
    for (auto& n : m.nodes) check(n.first >= 0 && size_t(n.first) + n.count <= m.corners.size());
    return m;
}

// Everything built into this level. Parts that say they are hidden are left out, like hidden meshes.
inline void readBuilt(const Package& pkg, std::vector<Built>& out, std::map<std::string, int>& why) {
    std::map<int, Model> models;
    for (int k = 1; k < int(pkg.objects.size()); ++k) {
        if (pkg.type(k) != "ModelComponent" || pkg.type(pkg.objects[k].outer) != "Level") continue;
        try {
            bool hidden = false;
            auto r = pkg.properties(k, [&](const auto& n, Reader v) { if (n == "HiddenGame") hidden = v.i() != 0; });
            if (hidden) { ++why["built: hidden"]; continue; }
            const int from = r.i();
            r.i(); // zone
            auto [f, fresh] = models.try_emplace(from);
            if (fresh) f->second = readModel(pkg, from);
            const Model& m = f->second;
            std::vector<Built> mine;
            for (int n = r.count(4096); n--;) {
                Built b;
                b.light = readLight(r);
                check(r.i() == k);
                b.material = r.i();
                Reader faces{r.take(2 * size_t(r.count(65535)))};
                r.take(4 * size_t(r.count(4096)));  // shadow maps of single lights
                r.take(16 * size_t(r.count(4096))); // lights that do not reach it
                std::map<int, uint32_t> number;
                auto& d = b.mesh;
                while (!faces.bytes.empty()) {
                    const auto& face = m.nodes.at(faces.get<uint16_t>());
                    for (int j = 2; j < face.count; ++j) {
                        int c[3] = {face.first, face.first + j - 1, face.first + j};
                        const V a = m.corners[c[0]].at;
                        const V cross_ = cross(m.corners[c[1]].at - a, m.corners[c[2]].at - a);
                        if (dot(cross_, cross_) < 1e-6f) continue;
                        if (dot(cross_, face.normal) > 0) std::swap(c[1], c[2]); // as in the meshes, whose triangles turn the other way round
                        for (int i : c) {
                            auto [g, isNew] = number.try_emplace(i, uint32_t(d.positions.size()));
                            if (isNew) {
                                const auto& q = m.corners[i];
                                d.positions.push_back(q.at);
                                auto& uv = d.uv.emplace_back();
                                uv[0] = q.uv;
                                uv[1] = q.light;
                                d.colours.push_back(~0u);
                            }
                            d.index.push_back(g->second);
                        }
                    }
                }
                if (d.index.empty()) continue;
                d.channels = 1; // a material that asks for another set gets this one, as in the game
                d.light = 1;
                d.sections.push_back({b.material, 0, int(d.index.size() / 3)});
                mine.push_back(std::move(b));
            }
            out.insert(out.end(), std::make_move_iterator(mine.begin()), std::make_move_iterator(mine.end()));
        } catch (const std::exception& e) { ++why[std::string("built, rejected: ") + e.what()]; }
    }
}
} // namespace city
