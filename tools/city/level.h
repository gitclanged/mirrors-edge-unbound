// Static meshes of one level part: geometry shared by name, one instance per placed mesh, its light and its material slots.
#pragma once
#include "package.h"
#include "vec.h"
#include <DirectXPackedVector.h>
#include <array>
#include <cmath>
#include <map>
#include <memory>

namespace city {
using bake::Bytes;
using bake::check;
using bake::Package;
using bake::Reader;
constexpr uint64_t loaded = uint64_t(1) << 57; // object flag: has a script state frame, i.e. is placed

struct Transform {
    V move{}, scale{1, 1, 1}, pivot{}, x, y, z;
    float uniform = 1;
    int pitch = 0, yaw = 0, roll = 0;
    bool hidden = false;
    void read(const std::string& key, Reader v) {
        if (key == "Location" || key == "Translation") move = v.get<V>();
        else if (key == "Rotation") { pitch = v.i(); yaw = v.i(); roll = v.i(); }
        else if (key == "DrawScale" || key == "Scale") uniform = v.get<float>();
        else if (key == "DrawScale3D" || key == "Scale3D") scale = v.get<V>();
        else if (key == "PrePivot") pivot = v.get<V>();
        else if (key == "bHidden" || key == "HiddenGame") hidden |= v.i() != 0;
        else if (key == "bPhysXMutatable" || key == "AbsoluteTranslation" || key == "AbsoluteRotation" || key == "AbsoluteScale") hidden |= v.i() != 0;
    }
    void prepare() {
        constexpr float k = 6.28318530718f / 65536;
        float cp = cosf((pitch & 65535) * k), sp = sinf((pitch & 65535) * k), cy = cosf((yaw & 65535) * k), sy = sinf((yaw & 65535) * k), cr = cosf((roll & 65535) * k), sr = sinf((roll & 65535) * k);
        x = V{cp * cy, cp * sy, sp} * (uniform * scale.x);
        y = V{sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp} * (uniform * scale.y);
        z = V{-cr * sp * cy - sr * sy, -cr * sp * sy + sr * cy, cr * cp} * (uniform * scale.z);
    }
    V apply(V p) const {
        p = p - pivot;
        return move + x * p.x + y * p.y + z * p.z;
    }
};

struct MeshData {
    struct Section { int material, first, triangles; };
    std::vector<V> positions;
    std::vector<std::array<UV, 4>> uv;
    std::vector<uint32_t> colours; // vertex colours, if there are any
    std::vector<uint32_t> index;
    std::vector<Section> sections;
    int channels = 0, light = 0;  // light: texture coordinate set of the light map
    std::vector<uint32_t> source; // number of each vertex in the game's own mesh
    // puts the texture coordinates a section's material uses into set 0; a corner used with different sets is doubled
    template <class Fn> void choose(Fn channelOf) {
        const uint32_t n = uint32_t(positions.size());
        std::vector<int> set(n, -1);
        for (uint32_t i = 0; i < n; ++i) source.push_back(i);
        if (light == 0) for (auto& u : uv) u[3] = u[0];
        const int keep = light == 0 ? 3 : light;
        std::vector<std::array<UV, 4>> own = uv;
        std::map<std::pair<uint32_t, int>, uint32_t> twin;
        for (size_t k = 0; k < sections.size(); ++k) {
            int c = channelOf(k);
            if (c < 0 || c >= channels || c >= 4) c = 0;
            for (int i = sections[k].first; i < sections[k].first + 3 * sections[k].triangles; ++i) {
                uint32_t& v = index[i];
                uint32_t from = v;
                if (set[from] < 0) set[from] = c;
                if (set[from] != c) {
                    auto [f, fresh] = twin.try_emplace({from, c}, uint32_t(positions.size()));
                    if (fresh) {
                        positions.push_back(positions[from]);
                        colours.push_back(colours[from]);
                        uv.push_back(own[from]);
                        source.push_back(from);
                    }
                    v = f->second;
                }
                uv[v][0] = own[from][c];
                uv[v][3] = own[from][keep];
            }
        }
        light = 3;
    }
};

// LOD 0 of a static mesh
inline MeshData readMesh(const Package& pkg, int id) {
    MeshData m;
    auto r = pkg.properties(id, [&](const auto& key, Reader v) { if (key == "LightMapCoordinateIndex") m.light = v.i(); });
    r.take(32); // bounds, physics body
    r.array(32); // collision tree
    r.array(8);
    check(r.i() == 16 && r.count(16) > 0);
    r.take(16); // no raw triangles
    int sections = r.count(1024);
    for (int s = 0; s < sections; ++s) {
        std::array<int, 9> a;
        for (int& v : a) v = r.i();
        r.take(8 * r.count());
        m.sections.push_back({a[0], a[4], a[5]});
    }
    check(r.i() == 12);
    int n = r.count(2 * 65536); // every corner twice, the second time for shadow volumes
    Reader pos{r.array(12)};
    check(n > 0 && pos.bytes.size() == 12u * n);
    m.channels = r.count(8);
    int stride = r.count(128);
    check(r.i() == n);
    bool full = r.i() != 0;
    int size = full ? 8 : 4;
    check(m.channels && stride == 12 + size * m.channels);
    if (m.light < 0 || m.light >= m.channels) m.light = 0;
    check(m.light < 4); // more sets are not kept
    Reader stream{r.array(stride)};
    check(stream.bytes.size() == size_t(n) * stride);
    auto half = [](uint16_t h) { return DirectX::PackedVector::XMConvertHalfToFloat(h); };
    for (int i = 0; i < n; ++i) {
        m.positions.push_back(pos.get<V>());
        check(dot(m.positions.back(), m.positions.back()) < 1e14f);
        Reader v{stream.take(stride)};
        v.take(8); // tangents
        m.colours.push_back(v.get<uint32_t>());
        auto& uv = m.uv.emplace_back();
        for (int c = 0; c < m.channels; ++c) {
            UV t;
            if (full) t = v.get<UV>();
            else { t.x = half(v.get<uint16_t>()); t.y = half(v.get<uint16_t>()); }
            if (c < 4) uv[c] = t;
        }
    }
    check(r.i() == 4 && r.i() == n);
    check(r.array(4).size() == size_t(n) * 4); // edge flags for shadow volumes
    int render = r.count(n);
    Reader ix{r.array(2)};
    while (!ix.bytes.empty()) {
        m.index.push_back(ix.get<uint16_t>());
        check(int(m.index.back()) < render);
    }
    m.positions.resize(render);
    m.uv.resize(render);
    m.colours.resize(render);
    for (auto& s : m.sections) check(s.first >= 0 && s.triangles >= 0 && size_t(s.first) + 3 * size_t(s.triangles) <= m.index.size());
    return m;
}

// the material of every section, as numbers of this package
struct Slot { int material, number; }; // the number tells which entry of a placed copy's own list replaces it, it is not always the place of the section
inline std::vector<Slot> meshMaterials(const Package& pkg, int id) {
    auto r = pkg.properties(id, [](const auto&, Reader) {});
    r.take(32);
    r.array(32);
    r.array(8);
    r.take(4);
    r.take(4 + 16);
    std::vector<Slot> out;
    for (int n = r.count(1024); n--;) {
        std::array<int, 9> a;
        for (int& v : a) v = r.i();
        out.push_back({a[0], a[8]});
        r.take(8 * r.count());
    }
    return out;
}

struct Light {
    int kind = 0; // 1 per vertex, 2 texture
    std::array<int, 3> texture{};
    std::array<V, 3> scale{};
    UV mul{1, 1}, add{};
    Bytes samples; // kind 1: three FColor per vertex
};
struct Placed {
    int actor = 0, mesh = 0;
    std::vector<int> materials; // overrides, 0 = the mesh's own
    std::shared_ptr<const MeshData> built; // not a placed mesh but walls of the level itself, see bsp.h; its one material is in `materials`
    float place[12]{};
    Light light;
    bool mirrored = false, noLight = false;
};

// A section shows entry `number` of the copy's list; is that empty, entry `number` of the mesh's list, which need not be the section's own.
inline int materialOf(const Placed& q, const std::vector<Slot>& own, size_t k) {
    const int n = own[k].number;
    if (n >= 0 && n < int(q.materials.size()) && q.materials[n]) return q.materials[n];
    return n >= 0 && n < int(own.size()) && own[n].material ? own[n].material : own[k].material;
}

// The baked light of a surface, as it stands behind the properties. Kind 0: none.
inline Light readLight(Reader& r) {
    Light l;
    l.kind = r.i();
    if (!l.kind) return l;
    check(l.kind == 1 || l.kind == 2);
    r.take(16 * r.count());
    if (l.kind == 1) {
        r.i(); // owner
        int flags = r.i(), n = r.count(), bytes = r.i();
        r.i();
        check(!flags && bytes == 12 * n);
        l.samples = r.take(bytes);
        for (V& s : l.scale) s = r.get<V>();
    } else {
        for (int k = 0; k < 3; ++k) {
            l.texture[k] = r.i();
            l.scale[k] = r.get<V>();
        }
        r.take(16);
        l.mul = r.get<UV>();
        l.add = r.get<UV>();
    }
    for (V s : l.scale) check(s.x >= 0 && s.y >= 0 && s.z >= 0 && s.x < 256 && s.y < 256 && s.z < 256);
    return l;
}

// false: nothing to draw here (hidden, no mesh, moving actor ...); why says so
inline bool readPlaced(const Package& pkg, int id, Placed& out, std::string& why) {
    int actor = pkg.objects.at(id).outer;
    if (actor <= 0 || !(pkg.objects[actor].flags & loaded)) return why = "template", false;
    out.actor = actor;
    const auto& owner = pkg.type(actor);
    if (owner != "StaticMeshActor") return why = "owner " + owner, false;
    Transform a, b;
    pkg.properties(actor, [&](const auto& k, Reader v) { a.read(k, v); });
    bool accepts = true;
    auto read = [&](const auto& k, Reader v) {
        b.read(k, v);
        if (k == "StaticMesh") out.mesh = v.i();
        if (k == "bAcceptsLights") accepts = v.i() != 0;
        if (k == "Materials") {
            out.materials.clear();
            for (int n = v.count(64); n--;) out.materials.push_back(v.i());
        }
    };
    int arch = pkg.objects[id].archetype;
    if (arch > 0 && pkg.type(arch) == "StaticMeshComponent") pkg.properties(arch, read);
    auto r = pkg.properties(id, read);
    if (a.hidden || b.hidden) return why = "hidden", false;
    if (out.mesh <= 0 || pkg.type(out.mesh) != "StaticMesh") return why = "mesh imported or none", false;
    out.noLight = !accepts;
    a.prepare();
    b.prepare();
    V o = a.apply(b.apply({})), x = a.apply(b.apply({1, 0, 0})) - o, y = a.apply(b.apply({0, 1, 0})) - o, z = a.apply(b.apply({0, 0, 1})) - o;
    float m[12] = {x.x, y.x, z.x, o.x, x.y, y.y, z.y, o.y, x.z, y.z, z.z, o.z};
    memcpy(out.place, m, sizeof m);
    out.mirrored = dot(cross(x, y), z) < 0;
    if (!r.count(16)) return why = "no light data", true;
    r.take(4 * r.count());
    r.take(4 * r.count());
    if (Reader look = r; look.i() == 0) return why = "light kind 0", true;
    out.light = readLight(r);
    return true;
}
} // namespace city
