// Offline inventory. facades <CookedPC> <empty output folder> [pictures]
// One line per upright section, including overrides. Local review material only.
#include "material.h"
#include "bsp.h"
#include <iostream>
using namespace city;

struct Face {
    float area = 0;
    V centre{}, normal{};
};

static Face wall(const MeshData& m, size_t section, const float* t) {
    auto at = [&](int k) {
        V p = m.positions[m.index[k]];
        if (!t) return p;
        return V{t[0]*p.x+t[1]*p.y+t[2]*p.z+t[3], t[4]*p.x+t[5]*p.y+t[6]*p.z+t[7], t[8]*p.x+t[9]*p.y+t[10]*p.z+t[11]};
    };
    Face f;
    float largest = 0;
    auto& s = m.sections[section];
    for (int k = s.first; k < s.first + 3 * s.triangles; k += 3) {
        V a = at(k), b = at(k+1), c = at(k+2), n = cross(b-a, c-a);
        float w = length(n) / 2;
        if (!w || fabsf(n.z) > w) continue; // within 30 degrees of vertical
        f.area += w;
        if (w > largest) {
            largest = w;
            f.centre = (a+b+c) * (1.f/3);
            f.normal = unit(n);
        }
    }
    return f;
}

int wmain(int argc, wchar_t** argv) try {
    if (argc < 3 || argc > 4 || (argc == 4 && wcscmp(argv[3], L"pictures"))) return 1;
    Library lib(argv[1]);
    fs::path dir(argv[2]);
    fs::create_directories(dir);
    std::ofstream sections(dir / "sections.tsv"), starts(dir / "starts.tsv"), materials(dir / "materials.tsv");
    auto point = [](auto& out, V p) { out << '\t' << p.x << '\t' << p.y << '\t' << p.z; };
    Materials mats(lib);
    std::set<std::string> seen;
    std::map<std::string, int> textures;
    int maps = 0, errors = 0;
    for (auto& [level, file] : lib.stems) {
        if (low(bake::pathText(file.extension())) != ".me1") continue;
        const auto pkg = lib.open(file);
        if (!pkg) { ++errors; continue; }
        ++maps;
        auto record = [&](int id, const std::string& mesh, int actor, int light, Face f) {
            if (!id || !f.area) return;
            auto name = pkg->path(id);
            sections << level << '\t' << mesh << '\t' << actor << '\t' << name << '\t' << light << '\t' << f.area;
            point(sections, f.centre);
            point(sections, f.normal);
            sections << '\n';
            if (!seen.insert(name).second) return;
            Baked b;
            b.name = name;
            b.from = {pkg.get(), id};
            Materials::Built m;
            materials << name;
            try {
                if (!mats.read(b, m)) throw std::runtime_error("unresolved");
                materials << '\t' << (m.g.flags | b.out.flags);
                for (auto& n : m.g.nodes) if (n.op == Graph::Sample && n.tex) {
                    auto& key = n.tex->path;
                    auto& t = n.tex->info;
                    auto [it, fresh] = textures.try_emplace(key, int(textures.size()));
                    materials << '\t' << it->second << ':' << t.w << 'x' << t.h << ':' << key;
                    if (argc > 3 && fresh && !t.mips.empty()) {
                        auto& p = t.mips.front();
                        std::ofstream out(dir / (std::to_string(it->second) + ".rgba"), std::ios::binary);
                        out.write((char*)&p.w, 4).write((char*)&p.h, 4).write((char*)p.p.data(), p.p.size()*4);
                    }
                }
            } catch (const std::exception&) { materials << "\t-1"; }
            materials << '\n';
        };
        std::map<int, MeshData> meshes;
        for (int k = 1; k < int(pkg->objects.size()); ++k) try {
            const auto& c = pkg->type(k);
            if (c.starts_with("LevelStreaming")) pkg->properties(k, [&](const auto& n, Reader v) {
                if (n == "PackageName") starts << level << '\t' << low(pkg->name(v)) << '\n';
            });
            if ((c == "PlayerStart" || low(c).find("checkpoint") != std::string::npos) && pkg->objects[k].flags & loaded)
                pkg->properties(k, [&](const auto& n, Reader v) {
                    if (n != "Location") return;
                    V p = v.get<V>();
                    if (dot(p,p) > 0) { starts << level; point(starts,p); starts << '\n'; }
                });
            if (c != "StaticMeshComponent") continue;
            Placed q;
            std::string why;
            if (!readPlaced(*pkg, k, q, why)) continue;
            if (!meshes.count(q.mesh)) meshes.emplace(q.mesh, readMesh(*pkg, q.mesh));
            auto own = meshMaterials(*pkg, q.mesh);
            for (size_t i = 0; i < own.size(); ++i)
                record(materialOf(q, own, i), pkg->path(q.mesh), q.actor, q.light.kind, wall(meshes.at(q.mesh), i, q.place));
        } catch (const std::exception&) { std::cerr << level << " export " << k << " skipped\n"; ++errors; }
        std::vector<Built> built;
        std::map<std::string, int> why;
        readBuilt(*pkg, built, why);
        for (auto& b : built) record(b.material, "bsp", 0, b.light.kind, wall(b.mesh, 0, nullptr));
        if (maps % 50 == 0) std::cout << maps << " maps\n" << std::flush;
    }
    std::cout << maps << " maps, " << seen.size() << " materials, " << errors << " read exceptions\n";
    return !sections || !materials || !starts || !lib.broken.empty();
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
