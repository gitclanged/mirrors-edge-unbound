// Sun, haze and sky of a chapter. The sky domes, with their colours per vertex, become one picture of all directions.
#pragma once
#include "light.h"
#include "material.h"
#include "work.h"

namespace city {
constexpr int skyWidth = 1024, skyHeight = 512;

inline Environment environment(Library& lib, const std::string& chapter, Object& cube) {
    Environment e{};
    e.skyTexture = e.cubeTexture = none;
    for (int k = 0; k < 3; ++k) e.cubeScale[k] = e.skyScale[k] = 1;
    e.sunDirection[2] = 1;
    // values the game's class has when a map does not name them
    e.hazeColour[0] = e.hazeColour[1] = 1;
    e.hazeColour[2] = .8f;
    e.hazeAngleStart = .5f; e.hazeAngleClamp = 2; e.hazeAngleCurve = 5;
    e.hazeDivider = 7500; e.hazeDistanceCurve = 1.5f;
    e.hazeMultiplier = 1; e.hazeNear = e.hazeFar = 10; e.hazeFarDistance = 1;
    bool on = false;
    for (std::string part : {"_p", "_ext_lgts", "_lgts"}) {
        auto* p = lib.package(chapter + part);
        if (!p) continue;
        for (int k = 1; k < int(p->objects.size()); ++k) {
            if (!(p->objects[k].flags & loaded)) continue;
            auto& type = p->type(k);
            if (type == "WorldInfo" && part == "_p")
                p->properties(k, [&](const auto& n, Reader v) {
                    if (n == "CubeMapOverride") { auto [q, id] = lib.resolve(*p, v.i()); cube = {q, id}; }
                    if (n != "DefaultPostProcessSettings") return;
                    for (auto& [f, r0] : Materials::fields(*p, v)) {
                        Reader r = r0;
                        auto vec = [&](float* t) { V x = r.get<V>(); t[0] = x.x; t[1] = x.y; t[2] = x.z; };
                        if (f == "HazeColor") vec(e.hazeColour);
                        else if (f == "HazeSunLocation") vec(e.hazeSun);
                        else if (f == "HazeAngleCurve") e.hazeAngleCurve = r.get<float>();
                        else if (f == "HazeAngleStart") e.hazeAngleStart = r.get<float>();
                        else if (f == "HazeDistanceCurve") e.hazeDistanceCurve = r.get<float>();
                        else if (f == "HazeDistanceDivider") e.hazeDivider = r.get<float>();
                        else if (f == "HazeAngleClampHigh") e.hazeAngleClamp = r.get<float>();
                        else if (f == "HazeTotalClampCloseHigh") e.hazeNear = r.get<float>();
                        else if (f == "HazeTotalClampFarHigh") e.hazeFar = r.get<float>();
                        else if (f == "HazeTotalClampFarDistance") e.hazeFarDistance = r.get<float>();
                        else if (f == "HazeTotalClampLow") e.hazeLow = r.get<float>();
                        else if (f == "HazeMultiplier") e.hazeMultiplier = r.get<float>();
                        else if (f == "HazeEnabled") on = r.i() != 0;
                    }
                });
            if (type != "DirectionalLightComponent") continue;
            int actor = p->objects[k].outer;
            if (actor <= 0) continue;
            Transform a;
            p->properties(actor, [&](const auto& n, Reader v) { a.read(n, v); });
            a.prepare();
            float power = 1;
            V colour{1, 1, 1};
            p->properties(k, [&](const auto& n, Reader v) {
                if (n == "Brightness") power = v.get<float>();
                if (n == "LightColor") { auto q = v.get<std::array<uint8_t, 4>>(); colour = {toLinear(q[2] / 255.f), toLinear(q[1] / 255.f), toLinear(q[0] / 255.f)}; }
            });
            if (a.x.z > -.05f || power * colour.y < e.sunColour[1]) continue;
            V d = unit(a.x) * -1;
            e.sunDirection[0] = d.x; e.sunDirection[1] = d.y; e.sunDirection[2] = d.z;
            e.sunColour[0] = colour.x * power; e.sunColour[1] = colour.y * power; e.sunColour[2] = colour.z * power;
        }
    }
    if (!on) e.hazeMultiplier = 0;
    return e;
}

// The chapter's cube as one picture, laid out like the sky (x, y, z of the vector the game's glass reads it with)
constexpr int cubeWidth = 512, cubeHeight = 256;
inline std::vector<uint8_t> flatCube(Library& lib, Object cube) {
    std::array<Picture, 6> face;
    const char* names[6] = {"FacePosX", "FaceNegX", "FacePosY", "FaceNegY", "FacePosZ", "FaceNegZ"};
    cube.pkg->properties(cube.id, [&](const auto& k, Reader v) {
        for (int f = 0; f < 6; ++f) if (k == names[f]) {
            auto [p, id] = lib.resolve(*cube.pkg, v.i());
            if (!p || !id) continue;
            auto t = readTexture(lib, *p, id, 256, false);
            if (!t.mips.empty()) face[f] = std::move(t.mips[0]);
        }
    });
    for (auto& f : face) if (!f.w) return {};
    std::vector<uint8_t> out(size_t(cubeWidth) * cubeHeight * 4);
    for (int y = 0; y < cubeHeight; ++y)
        for (int x = 0; x < cubeWidth; ++x) {
            float a = ((x + .5f) / cubeWidth - .5f) * 6.2831853f, b = (y + .5f) / cubeHeight * 3.14159265f;
            V d{sinf(b) * cosf(a), sinf(b) * sinf(a), cosf(b)};
            float ax = fabsf(d.x), ay = fabsf(d.y), az = fabsf(d.z), m = std::max({ax, ay, az}), s, t;
            int f;
            if (m == ax) { f = d.x > 0 ? 0 : 1; s = d.x > 0 ? -d.z : d.z; t = -d.y; }
            else if (m == ay) { f = d.y > 0 ? 2 : 3; s = d.x; t = d.y > 0 ? d.z : -d.z; }
            else { f = d.z > 0 ? 4 : 5; s = d.z > 0 ? d.x : -d.x; t = -d.y; }
            auto& p = face[f];
            float u = std::clamp((s / m + 1) / 2 * p.w - .5f, 0.f, p.w - 1.f), v = std::clamp((t / m + 1) / 2 * p.h - .5f, 0.f, p.h - 1.f);
            int i = int(u), j = int(v);
            V c{};
            for (int q = 0; q < 4; ++q) {
                auto& e = p.p[size_t(std::min(j + (q >> 1), p.h - 1)) * p.w + std::min(i + (q & 1), p.w - 1)];
                c = c + V{toLinear(e.r / 255.f), toLinear(e.g / 255.f), toLinear(e.b / 255.f)} * ((q & 1 ? u - i : 1 - u + i) * (q >> 1 ? v - j : 1 - v + j));
            }
            uint32_t v4 = packLight(c);
            memcpy(&out[4 * (size_t(y) * cubeWidth + x)], &v4, 4);
        }
    return out;
}

inline bool isSky(const std::string& material) { return material.starts_with("l_skydome.") || material.starts_with("l_sun."); }

inline std::vector<uint8_t> bakeSky(Materials& mats, const std::vector<std::pair<Placed*, const Package*>>& placed) {
    struct Tri { V a, u, v; std::array<UV, 3> uv; uint32_t colour[3]; int layer; };
    struct Layer { Baked b; Materials::Built m; int channel = 0; };
    std::vector<Tri> tris;
    std::deque<Layer> layers;
    for (auto& [q, pkg] : placed) {
        auto own = meshMaterials(*pkg, q->mesh);
        bool sky = false;
        for (size_t k = 0; k < own.size(); ++k) { int id = materialOf(*q, own, k); sky |= id && isSky(pkg->path(id)); }
        if (!sky) continue;
        auto mesh = readMesh(*pkg, q->mesh);
        for (size_t k = 0; k < mesh.sections.size(); ++k) {
            int id = materialOf(*q, own, k);
            if (!id || !isSky(pkg->path(id))) continue;
            auto& l = layers.emplace_back();
            l.b.name = pkg->path(id);
            l.b.from = {pkg, id};
            if (!mats.read(l.b, l.m)) { layers.pop_back(); continue; }
            for (auto& n : l.m.g.nodes) if (n.op == Graph::Coord) l.channel = std::min(n.channel, mesh.channels - 1);
            for (int t = 0; t < mesh.sections[k].triangles; ++t) {
                Tri o{};
                V p[3];
                for (int c = 0; c < 3; ++c) {
                    uint32_t i = mesh.index[mesh.sections[k].first + 3 * t + c];
                    V v = mesh.positions[i];
                    const float* m = q->place;
                    p[c] = {m[0] * v.x + m[1] * v.y + m[2] * v.z + m[3], m[4] * v.x + m[5] * v.y + m[6] * v.z + m[7], m[8] * v.x + m[9] * v.y + m[10] * v.z + m[11]};
                    o.uv[c] = mesh.uv[i][l.channel];
                    o.colour[c] = mesh.colours[i];
                }
                o.a = p[0]; o.u = p[1] - p[0]; o.v = p[2] - p[0];
                o.layer = int(layers.size()) - 1;
                tris.push_back(o);
            }
        }
    }
    if (tris.empty()) return {};
    const V eye{0, 0, 6000};
    std::vector<V> out(size_t(skyWidth) * skyHeight);
    std::vector<uint8_t> empty(out.size());
    parallel(skyHeight, [&](size_t y) {
        struct Hit { float t, u, v; int tri; };
        std::vector<std::vector<Hit>> hits(skyWidth);
        for (int x = 0; x < skyWidth; ++x) {
            float a = ((x + .5f) / skyWidth - .5f) * 6.2831853f, b = (y + .5f) / skyHeight * 3.14159265f;
            V d{sinf(b) * cosf(a), sinf(b) * sinf(a), cosf(b)};
            for (int i = 0; i < int(tris.size()); ++i) {
                auto& t = tris[i];
                V p = cross(d, t.v), w = eye - t.a, r = cross(w, t.u);
                float det = dot(t.u, p);
                if (fabsf(det) < 1e-9f) continue;
                float u = dot(w, p) / det, v = dot(d, r) / det, s = dot(t.v, r) / det;
                if (u < 0 || v < 0 || u + v > 1 || s <= 0) continue;
                hits[x].push_back({s, u, v, i});
            }
            std::sort(hits[x].begin(), hits[x].end(), [](const Hit& a, const Hit& b) { return a.t > b.t; }); // far to near
            empty[y * skyWidth + x] = hits[x].empty();
        }
        size_t deepest = 0;
        for (auto& h : hits) deepest = std::max(deepest, h.size());
        std::vector<Values> val;
        std::vector<float> pu(1), pv(1);
        std::array<std::vector<float>, 4> colour;
        for (auto& c : colour) c.resize(1);
        for (int x = 0; x < skyWidth; ++x)
            for (auto& h : hits[x]) {
                auto& t = tris[h.tri];
                auto& l = layers[t.layer];
                float k[3] = {1 - h.u - h.v, h.u, h.v};
                pu[0] = pv[0] = 0;
                for (auto& c : colour) c[0] = 0;
                for (int c = 0; c < 3; ++c) {
                    pu[0] += t.uv[c].x * k[c];
                    pv[0] += t.uv[c].y * k[c];
                    for (int q = 0; q < 4; ++q) colour[q][0] += k[c] * float(t.colour[c] >> (q == 3 ? 24 : 16 - 8 * q) & 255) / 255;
                }
                Materials::run(l.m.g, l.channel, pu.data(), pv.data(), 1, val, 0, &colour);
                auto get = [&](int c) { return std::clamp(l.m.take(val, Materials::Built::Glow, c, 0), 0.f, 100.f); };
                V e{get(0), get(1), get(2)};
                V& o = out[y * skyWidth + x];
                float a = l.m.additive ? 0 : l.b.out.flags & SeeThrough ? sat(l.m.take(val, Materials::Built::Opacity, 0, 0)) : 1;
                o = l.m.additive ? o + e : o * (1 - a) + e * a;
            }
    });
    for (int x = 0; x < skyWidth; ++x) // below the dome: its lowest colour
        for (int y = 1; y < skyHeight; ++y) if (empty[size_t(y) * skyWidth + x]) out[size_t(y) * skyWidth + x] = out[size_t(y - 1) * skyWidth + x];
    std::vector<uint8_t> packed(out.size() * 4);
    for (size_t i = 0; i < out.size(); ++i) { uint32_t v = packLight(out[i]); memcpy(&packed[4 * i], &v, 4); }
    return packed;
}
} // namespace city
