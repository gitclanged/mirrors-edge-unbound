// Turns the prepared city of one chapter (tools/city/format.h) into the arrays the ray pass of the renderer reads:
// per level part a triangle tree, the triangles in the order of its leaves, what is needed to colour a hit, and the two lists for drawing.
// Plain processor work, no graphics. Meant for the preparing tool on the player's PC; the result holds the game's data and is never shipped.
#pragma once
#include "format.h"
#include "../../src/render/city_api.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <queue>
#include <unordered_map>

namespace city {

struct PackedPart {
    std::vector<UbCityNode> nodes; // the first `top` ones ordered by size
    uint32_t top = 0;
    std::vector<UbCityTriangle> triangles;
    std::vector<UbCityShade> shades;
    std::vector<UbCityPlane> planes;
    std::vector<UbCityGlassVertex> glassVertices;
    std::vector<uint32_t> glassIndices;
    std::vector<float> solidVertices;
    std::vector<uint32_t> solidIndices;
    std::vector<UbCityChunk> chunks; // boxes of the drawing lists, for leaving out what is not in view
    float lo[3], hi[3];
};
struct PackedTextures {
    std::vector<UbCityClass> classes;
    struct Place { uint32_t kind, layer; };
    std::vector<Place> place;                  // per texture of the scene
    uint32_t masks = none;                     // class of the masks, texels in Scene::paneTexels
};

inline uint32_t packHalf(float f) {
    uint32_t b;
    memcpy(&b, &f, 4);
    uint32_t s = b >> 16 & 0x8000;
    int e = int(b >> 23 & 255) - 112;
    uint32_t m = b & 0x7fffff;
    if (e >= 31) return s | 0x7bff;
    if (e <= 0) {
        if (e < -10) return s;
        m |= 0x800000;
        return s | (m >> (14 - e)) + (m >> (13 - e) & 1);
    }
    return std::min<uint32_t>(s | 0x7bff, (s | uint32_t(e) << 10 | m >> 13) + (m >> 12 & 1));
}
inline uint32_t packHalf2(float a, float b) { return packHalf(a) | packHalf(b) << 16; }
inline uint32_t packE5(const float* c) {
    float v[3], top = 0;
    for (int k = 0; k < 3; ++k) top = std::max(top, v[k] = std::clamp(c[k], 0.f, 65408.f));
    if (top < 1e-9f) return 0;
    int e = std::max(-16, int(std::floor(std::log2(top)))) + 16;
    float scale = std::ldexp(1.f, 24 - e);
    if (int(top * scale + 0.5f) == 512) ++e, scale *= 0.5f;
    return uint32_t(v[0] * scale + 0.5f) | uint32_t(v[1] * scale + 0.5f) << 9 | uint32_t(v[2] * scale + 0.5f) << 18 | uint32_t(e) << 27;
}

// ---------------------------------------------------------------- tree

struct TreeInput { float lo[3], hi[3]; uint32_t id; };

struct Box {
    float lo[3]{1e30f, 1e30f, 1e30f}, hi[3]{-1e30f, -1e30f, -1e30f};
    void add(const float* l, const float* h) { for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], l[k]), hi[k] = std::max(hi[k], h[k]); }
    float area() const { float x = hi[0] - lo[0], y = hi[1] - lo[1], z = hi[2] - lo[2]; return x < 0 ? 0 : x * y + y * z + z * x; }
};

// Binned surface area rule. `leaf(i)` is asked for the finished node of a single item when max == 1 (joining trees), else leaves hold up to 32 items.
template <int Bins, class Item, class BoxOf>
void split(std::vector<Item>& p, uint32_t a, uint32_t b, const Box& centres, BoxOf boxOf, bool force, float own, uint32_t& mid) {
    float best = 1e38f;
    int axis = -1, cut = 0;
    for (int k = 0; k < 3; ++k) {
        float width = centres.hi[k] - centres.lo[k];
        if (width < 1e-3f) continue;
        Box bin[Bins];
        uint32_t n[Bins]{};
        float scale = (Bins - 0.01f) / width;
        for (uint32_t i = a; i < b; ++i) {
            auto& q = boxOf(p[i]);
            int j = std::clamp(int((q.lo[k] + q.hi[k] - centres.lo[k]) * scale), 0, Bins - 1);
            bin[j].add(q.lo, q.hi);
            ++n[j];
        }
        float right[Bins];
        Box r;
        uint32_t c = 0;
        for (int i = Bins - 1; i > 0; --i) {
            if (n[i]) r.add(bin[i].lo, bin[i].hi);
            c += n[i];
            right[i] = r.area() * float(c);
        }
        Box l;
        c = 0;
        for (int i = 0; i < Bins - 1; ++i) {
            if (n[i]) l.add(bin[i].lo, bin[i].hi);
            c += n[i];
            if (!c || c == b - a) continue;
            float cost = l.area() * float(c) + right[i + 1];
            if (cost < best) best = cost, axis = k, cut = i;
        }
    }
    mid = a;
    if (axis >= 0 && (force || best + own < own * float(b - a))) {
        float scale = (Bins - 0.01f) / (centres.hi[axis] - centres.lo[axis]);
        mid = uint32_t(std::partition(p.begin() + a, p.begin() + b, [&](const Item& i) {
                           auto& q = boxOf(i);
                           return std::clamp(int((q.lo[axis] + q.hi[axis] - centres.lo[axis]) * scale), 0, Bins - 1) <= cut;
                       }) - p.begin());
    }
    if ((mid == a || mid == b) && force && b - a > 32) mid = (a + b) / 2;
}

// First two boxes a node: 0 is the root, 1 stays empty, sisters at 2n and 2n + 1. count 0: children at left and left + 1.
struct TreePair { float lo[3]; uint32_t left; float hi[3]; uint32_t count; };
// On return `items` is in leaf order.
inline std::vector<TreePair> buildTree(std::vector<TreeInput>& items) {
    std::vector<TreePair> nodes(2);
    struct Work { uint32_t node, a, b; };
    std::vector<Work> work{{0, 0, uint32_t(items.size())}};
    auto self = [](const TreeInput& i) -> const TreeInput& { return i; };
    while (!work.empty()) {
        Work w = work.back();
        work.pop_back();
        Box box, centres;
        for (uint32_t i = w.a; i < w.b; ++i) {
            box.add(items[i].lo, items[i].hi);
            float c[3];
            for (int k = 0; k < 3; ++k) c[k] = items[i].lo[k] + items[i].hi[k];
            centres.add(c, c);
        }
        TreePair n{};
        memcpy(n.lo, box.lo, 12);
        memcpy(n.hi, box.hi, 12);
        n.left = w.a;
        n.count = w.b - w.a;
        uint32_t mid = w.a;
        if (n.count > 2) split<16>(items, w.a, w.b, centres, self, n.count > 8, box.area(), mid);
        if (mid > w.a && mid < w.b) {
            n.left = uint32_t(nodes.size());
            n.count = 0;
            nodes.resize(nodes.size() + 2);
            work.push_back({n.left, w.a, mid});
            work.push_back({n.left + 1, mid, w.b});
        }
        nodes[w.node] = n;
    }
    return nodes;
}

// Then four boxes a node: the larger boxes are opened until there are four. The largest nodes come first (what the joined top may
// cut open), `top` of them, the rest branch by branch.
inline std::vector<UbCityNode> widenTree(const std::vector<TreePair>& in, uint32_t limit, uint32_t& top) {
    std::vector<UbCityNode> out(1);
    auto area = [&](uint32_t i) { Box b; b.add(in[i].lo, in[i].hi); return b.area(); };
    struct Open { float area; uint32_t from, to; bool operator<(const Open& o) const { return area < o.area; } };
    // writes one node, hands what is below it to `next`
    auto write = [&](const Open& o, auto next) {
        uint32_t list[4] = {o.from}, n = 1;
        while (n < 4) {
            int best = -1;
            for (uint32_t i = 0; i < n; ++i) if (!in[list[i]].count && (best < 0 || area(list[i]) > area(list[best]))) best = int(i);
            if (best < 0) break;
            uint32_t left = in[list[best]].left;
            list[best] = left, list[n++] = left + 1;
        }
        UbCityNode node{};
        for (uint32_t i = 0; i < 4; ++i) {
            for (int k = 0; k < 3; ++k) node.lo[k][i] = i < n ? in[list[i]].lo[k] : 1e30f, node.hi[k][i] = i < n ? in[list[i]].hi[k] : -1e30f;
            if (i >= n) continue;
            auto& c = in[list[i]];
            if (c.count) { node.child[i] = c.left | c.count << UbCityPlaceBits; continue; }
            node.child[i] = uint32_t(out.size());
            out.emplace_back();
            next(Open{area(list[i]), list[i], node.child[i]});
        }
        out[o.to] = node;
    };
    std::priority_queue<Open> open;
    open.push({1e38f, 0, 0});
    std::vector<Open> rest;
    while (!open.empty()) {
        Open o = open.top();
        open.pop();
        if (out.size() >= limit) rest.push_back(o);
        else write(o, [&](Open n) { open.push(n); });
    }
    top = uint32_t(out.size());
    for (size_t i = rest.size(); i--;) {
        std::vector<Open> stack{rest[i]};
        while (!stack.empty()) {
            Open o = stack.back();
            stack.pop_back();
            write(o, [&](Open n) { stack.push_back(n); });
        }
    }
    return out;
}

// ---------------------------------------------------------------- textures and materials

inline PackedTextures packTextures(Scene& s) {
    PackedTextures r;
    std::map<std::array<uint32_t, 4>, uint32_t> known;
    for (size_t i = 0; i < s.textures.size(); ++i) {
        auto& t = s.textures[i];
        uint32_t kind = t.kind <= 2 ? uint32_t(UbCityBC1) : t.kind == 3 ? uint32_t(UbCityE5B9G9R9) : t.kind == 4 ? uint32_t(UbCityBC7) : t.kind - 100;
        auto f = known.try_emplace({t.w, t.h, t.mips, kind}, uint32_t(r.classes.size())).first;
        if (f->second < r.classes.size() && r.classes[f->second].layers == UbCityMaxLayers) f->second = uint32_t(r.classes.size()); // full, one more of this size
        if (f->second == r.classes.size()) r.classes.push_back({t.w, t.h, t.mips, 0, kind});
        r.place.push_back({f->second, r.classes[f->second].layers++});
    }
    // the masks of the glass, last
    if (const uint32_t masks = uint32_t(s.paneTexels.size() / Pane::bytes); masks && !s.panes.empty()) r.masks = uint32_t(r.classes.size()), r.classes.push_back({Pane::size, Pane::size, Pane::mips, masks, UbCityR8});
    return r;
}
inline uint32_t placeOf(const PackedTextures& t, uint32_t i) { return i == none ? UbCityNoTexture : UbCityPlace(t.place[i].kind, t.place[i].layer); }

inline std::vector<UbCityMaterial> packMaterials(const Scene& s, const PackedTextures& t) {
    std::vector<UbCityMaterial> r;
    for (auto& m : s.materials) {
        UbCityMaterial o{};
        o.textures = placeOf(t, m.colour) | placeOf(t, m.glow) << 16;
        o.flags = m.flags;
        o.tint[0] = packHalf2(m.tint[0], m.tint[1]);
        o.tint[1] = packHalf2(m.tint[2], m.glowTint[0]);
        o.tint[2] = packHalf2(m.glowTint[1], m.glowTint[2]);
        auto width = [&](uint32_t i) { return i == none ? 0.f : std::log2(float(s.textures[i].w)); };
        o.widths = packHalf2(width(m.colour), width(m.glow));
        // glass seen in glass: takes its own part of the chapter's cube
        if (size_t i = r.size(); i < s.mirrors.size() && s.mirrors[i].tint[0] + s.mirrors[i].tint[1] + s.mirrors[i].tint[2] > 0) {
            auto& q = s.mirrors[i];
            o.mirror = placeOf(t, q.texture) | 1u << 16 | (q.glow ? 1u << 17 : 0u) | (q.texture == none ? 0u : uint32_t(std::lround(width(q.texture)))) << 20;
            const float v[10] = {q.tint[0], q.tint[1], q.tint[2], q.facing, q.edge, q.power, q.bright, q.rest[0], q.rest[1], q.rest[2]};
            for (int k = 0; k < 5; ++k) o.mirrorValues[k] = packHalf2(v[2 * k], v[2 * k + 1]);
        }
        r.push_back(o);
    }
    return r;
}

// ---------------------------------------------------------------- one level part

// Ledges, frames and the sides of pipes: flat pieces narrower than this (world units, 1 = 1 cm) keep the game's own picture. From a
// little distance they are one or two pixels wide, a mirror there only glitters, and nobody can tell what is seen in it.
inline float narrowest() { static const float w = getenv("NARROW") ? float(atof(getenv("NARROW"))) : 32.f; return w; }

// For each triangle of one section: does it belong to a narrow piece? A piece is what hangs together over edges and is flat.
inline std::vector<bool> narrowPieces(const std::vector<std::array<float, 3>>& world, const uint32_t* index, uint32_t triangles) {
    std::vector<bool> r(triangles);
    if (narrowest() <= 0) return r;
    std::vector<uint32_t> piece(triangles);
    std::vector<std::array<float, 4>> flat(triangles); // direction and area
    auto root = [&](uint32_t i) { while (piece[i] != i) i = piece[i] = piece[piece[i]]; return i; };
    using Point = std::array<int, 3>;
    struct Hash { size_t operator()(const std::array<Point, 2>& e) const { uint32_t h = 2166136261u; for (auto& p : e) for (int v : p) h = (h ^ uint32_t(v)) * 16777619u; return h; } };
    std::unordered_map<std::array<Point, 2>, uint32_t, Hash> edges;
    edges.reserve(triangles * 2);
    for (uint32_t t = 0; t < triangles; ++t) {
        piece[t] = t;
        const std::array<float, 3>* v[3] = {&world[index[3 * t]], &world[index[3 * t + 1]], &world[index[3 * t + 2]]};
        float a[3], b[3];
        for (int k = 0; k < 3; ++k) a[k] = (*v[1])[k] - (*v[0])[k], b[k] = (*v[2])[k] - (*v[0])[k];
        float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}, len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int k = 0; k < 3; ++k) flat[t][k] = len > 0 ? n[k] / len : 0;
        flat[t][3] = len / 2;
        if (!(len > 0)) continue;
        for (int j = 0; j < 3; ++j) {
            std::array<Point, 2> e;
            for (int k = 0; k < 3; ++k) e[0][k] = int(std::lround((*v[j])[k])), e[1][k] = int(std::lround((*v[(j + 1) % 3])[k]));
            if (e[1] < e[0]) std::swap(e[0], e[1]);
            auto f = edges.try_emplace(e, t);
            if (f.second) continue;
            auto& o = flat[f.first->second];
            if (std::fabs(o[0] * flat[t][0] + o[1] * flat[t][1] + o[2] * flat[t][2]) > 0.9998f) piece[root(t)] = root(f.first->second);
            f.first->second = t;
        }
    }
    struct Size { Box box; float area = 0; };
    std::unordered_map<uint32_t, Size> sizes;
    for (uint32_t t = 0; t < triangles; ++t) {
        auto& z = sizes[root(t)];
        z.area += flat[t][3];
        for (int j = 0; j < 3; ++j) z.box.add(world[index[3 * t + j]].data(), world[index[3 * t + j]].data());
    }
    for (uint32_t t = 0; t < triangles; ++t) {
        auto& z = sizes[root(t)];
        float d = 0;
        for (int k = 0; k < 3; ++k) d += (z.box.hi[k] - z.box.lo[k]) * (z.box.hi[k] - z.box.lo[k]);
        r[t] = z.area < narrowest() * std::sqrt(d);
    }
    return r;
}

inline PackedPart packPart(const Scene& s, const PackedTextures& tex, uint32_t part) {
    PackedPart r;
    Box all;
    std::vector<TreeInput> items;
    std::vector<UbCityTriangle> T;
    std::vector<UbCityShade> S;
    struct PlaneKey { int x, y, z, d; bool operator==(const PlaneKey& o) const { return x == o.x && y == o.y && z == o.z && d == o.d; } };
    struct Hash { size_t operator()(const PlaneKey& k) const { return size_t(k.x * 73856093u ^ k.y * 19349663u ^ k.z * 83492791u ^ k.d * 2654435761u); } };
    std::unordered_map<PlaneKey, uint32_t, Hash> planeOf;
    struct CornerKey { float p[3]; uint32_t plane; float uv[2]; uint32_t mask; bool operator==(const CornerKey& o) const { return !memcmp(this, &o, 28); } };
    struct CornerHash { size_t operator()(const CornerKey& k) const { uint32_t h = (k.plane * 31 + k.mask) * 2654435761u; for (float f : {k.p[0], k.p[1], k.p[2], k.uv[0], k.uv[1]}) { uint32_t b; memcpy(&b, &f, 4); h = (h ^ b) * 16777619u; } return h; } };
    std::unordered_map<CornerKey, uint32_t, CornerHash> cornerOf;
    uint32_t last[2] = {none, none};
    auto& P = s.parts[part];
    // near things one after the other, so that what is out of view can be left out in groups
    std::vector<std::pair<uint32_t, uint32_t>> order;
    for (uint32_t ii = P.firstInstance; ii < P.firstInstance + P.instances; ++ii) {
        auto& in = s.instances[ii];
        auto& m = s.meshes[in.mesh];
        uint32_t code = 0;
        for (int k = 0; k < 3; ++k) {
            float c = in.place[4 * k + 3];
            for (int j = 0; j < 3; ++j) c += in.place[4 * k + j] * (m.lo[j] + m.hi[j]) / 2;
            uint32_t q = uint32_t(std::clamp((c - P.lo[k]) / std::max(1.f, std::max({P.hi[0] - P.lo[0], P.hi[1] - P.lo[1], P.hi[2] - P.lo[2]})), 0.f, 1.f) * 1023);
            for (int b = 0; b < 10; ++b) code |= (q >> b & 1) << (3 * b + k);
        }
        order.push_back({code, ii});
    }
    std::sort(order.begin(), order.end());
    for (auto& [code, ii] : order) {
        auto& in = s.instances[ii];
        auto& m = s.meshes[in.mesh];
        auto& a = in.place;
        std::vector<std::array<float, 3>> world(m.vertices);
        for (uint32_t v = 0; v < m.vertices; ++v)
            for (int k = 0; k < 3; ++k) {
                auto* p = &s.positions[3 * size_t(m.firstVertex + v)];
                world[v][k] = a[4 * k] * p[0] + a[4 * k + 1] * p[1] + a[4 * k + 2] * p[2] + a[4 * k + 3];
            }
        double det = (a[0] * (a[5] * a[10] - a[6] * a[9]) - a[1] * (a[4] * a[10] - a[6] * a[8]) + a[2] * (a[4] * a[9] - a[5] * a[8]));
        float size = float(std::log2(std::max(std::fabs(det), 1e-9)) / 3);
        uint32_t solidBase = none;
        for (uint32_t k = 0; k < m.sections; ++k) {
            auto& c = s.sections[m.firstSection + k];
            uint32_t mi = s.instanceMaterials[in.firstMaterial + k];
            auto& mat = s.materials[mi];
            if (mat.flags & (SeeThrough | Sky)) continue;
            Pane pane{uint32_t(mat.flags & Glass ? Pane::Everywhere : Pane::Nothing)};
            if (!s.panes.empty()) pane = s.panes[mi];
            const bool painted = (pane.flags & Pane::Painted) != 0;
            const bool mirror = pane.kind != Pane::Nothing && (!painted || in.lightTexture != none || in.firstLight != none); // walls that never show anything of the city are drawn like all other things
            const std::vector<bool> narrow = mirror ? narrowPieces(world, &s.indices[c.firstIndex], c.triangles) : std::vector<bool>();
            UbCityChunk chunks[2]{};
            Box boxes[2];
            for (uint32_t g = 0; g < 2; ++g) chunks[g].glass = g, chunks[g].firstIndex = uint32_t(g ? r.glassIndices.size() : r.solidIndices.size());
            float lightDensity = 0;
            uint32_t light = 0xffff;
            if (in.lightTexture != none) {
                light = placeOf(tex, in.lightTexture);
                lightDensity = c.lightDensity - size + 0.5f * std::log2(std::max(1e-9f, std::fabs(in.lightUV[0] * in.lightUV[1]))) + std::log2(float(s.textures[in.lightTexture].w));
            }
            const uint32_t dens = packHalf2(c.density + mat.uvDensity - size, lightDensity);
            if (solidBase == none && (!mirror || painted || std::find(narrow.begin(), narrow.end(), true) != narrow.end())) {
                solidBase = uint32_t(r.solidVertices.size() / 3);
                for (auto& w : world) r.solidVertices.insert(r.solidVertices.end(), w.begin(), w.end());
            }
            for (uint32_t t = 0; t < c.triangles; ++t) {
                const uint32_t* ix = &s.indices[c.firstIndex + 3 * size_t(t)];
                const float* v[3] = {world[ix[0]].data(), world[ix[1]].data(), world[ix[2]].data()};
                UbCityTriangle q{};
                TreeInput b{};
                for (int j = 0; j < 3; ++j) {
                    q.a[j] = v[0][j];
                    q.e1[j] = v[1][j] - v[0][j];
                    q.e2[j] = v[2][j] - v[0][j];
                    b.lo[j] = std::min({v[0][j], v[1][j], v[2][j]});
                    b.hi[j] = std::max({v[0][j], v[1][j], v[2][j]});
                }
                float n[3] = {q.e1[1] * q.e2[2] - q.e1[2] * q.e2[1], q.e1[2] * q.e2[0] - q.e1[0] * q.e2[2], q.e1[0] * q.e2[1] - q.e1[1] * q.e2[0]};
                float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (!(len > 0)) continue; // no surface, never hit
                all.add(b.lo, b.hi);
                const bool upright = std::fabs(n[2]) < .2f * len;
                const bool glass = mirror && !narrow[t] && (!painted || upright);
                boxes[glass].add(b.lo, b.hi);
                q.flags = mat.flags & CutOut ? 1u : 0u;
                UbCityShade h{};
                float shift[2]{};
                for (int j = 0; j < 3; ++j) {
                    auto& vx = s.vertices[size_t(m.firstVertex) + ix[j]];
                    float uv[2] = {vx.u * mat.uv[0] + mat.uvAdd[0], vx.v * mat.uv[1] + mat.uvAdd[1]};
                    if (!j) shift[0] = std::floor(uv[0]), shift[1] = std::floor(uv[1]);
                    h.uv[j][0] = uv[0] - shift[0];
                    h.uv[j][1] = uv[1] - shift[1];
                    if (light != 0xffff) {
                        auto u16 = [](float f) { return uint32_t(std::clamp(f, 0.f, 1.f) * 65535 + 0.5f); };
                        h.light[j] = u16(vx.lu / 65535.f * in.lightUV[0] + in.lightUV[2]) | u16(vx.lv / 65535.f * in.lightUV[1] + in.lightUV[3]) << 16;
                    } else h.light[j] = in.firstLight != none ? s.vertexLight[size_t(in.firstLight) + ix[j]] : packE5(in.light);
                }
                h.lightScale = packE5(in.light);
                h.material = mi | light << 16;
                h.densities = dens;
                b.id = uint32_t(T.size());
                T.push_back(q);
                S.push_back(h);
                items.push_back(b);
                if (!glass) {
                    // drawn from the front only, as the game does
                    for (int j = 0; j < 3; ++j) r.solidIndices.push_back(solidBase + ix[det < 0 ? 2 - j : j]);
                    if (mat.flags & TwoSided) for (int j = 0; j < 3; ++j) r.solidIndices.push_back(solidBase + ix[det < 0 ? j : 2 - j]);
                    continue;
                }
                // one number per flat surface: neighbours on the same wall may be mixed, others never
                float d = 0;
                for (int j = 0; j < 3; ++j) n[j] /= len, d += n[j] * v[0][j];
                // both sides of a wall count as the same plane
                int big = std::fabs(n[0]) > std::fabs(n[1]) ? (std::fabs(n[0]) > std::fabs(n[2]) ? 0 : 2) : (std::fabs(n[1]) > std::fabs(n[2]) ? 1 : 2);
                if (n[big] < 0) { for (float& f : n) f = -f; d = -d; }
                uint32_t plane = none;
                PlaneKey key{int(std::floor(n[0] * 256)), int(std::floor(n[1] * 256)), int(std::floor(n[2] * 256)), int(std::floor(d / 4))};
                for (int z = 0; z < 81 && plane == none; ++z) {
                    int e = (z + 40) % 81; // the own cell first
                    auto f = planeOf.find({key.x + e % 3 - 1, key.y + e / 3 % 3 - 1, key.z + e / 9 % 3 - 1, key.d + e / 27 - 1});
                    if (f == planeOf.end()) continue;
                    auto& o = r.planes[f->second];
                    float dn = std::fabs(o.n[0] - n[0]) + std::fabs(o.n[1] - n[1]) + std::fabs(o.n[2] - n[2]);
                    float off = 0;
                    for (int j = 0; j < 3; ++j) off = std::max(off, std::fabs(o.n[0] * v[j][0] + o.n[1] * v[j][1] + o.n[2] * v[j][2] - o.d));
                    if (dn < 0.003f && off < 0.5f) plane = f->second;
                }
                if (plane == none) {
                    plane = uint32_t(r.planes.size());
                    r.planes.push_back({{n[0], n[1], n[2]}, d});
                    planeOf[key] = plane;
                }
                for (int j = 0; j < 3; ++j) {
                    CornerKey ck{{v[j][0], v[j][1], v[j][2]}, plane, {0, 0}, UbCityNoMask};
                    if (pane.kind == Pane::Masked) {
                        auto& vx = s.vertices[size_t(m.firstVertex) + ix[j]];
                        ck.uv[0] = vx.u * mat.uv[0] + mat.uvAdd[0], ck.uv[1] = vx.v * mat.uv[1] + mat.uvAdd[1], ck.mask = pane.layer;
                    }
                    if ((pane.flags & Pane::Window) && upright) {
                        ck.mask |= UbCityWindow;
                        if (pane.flags & Pane::Painted) ck.mask |= UbCityPaint;
                        if ((pane.flags & Pane::Boost) && (in.lightTexture != none || in.firstLight != none)) ck.mask |= UbCityBoost;
                        if ((ck.mask & (UbCityPaint | UbCityBoost)) && (pane.flags & Pane::Fine)) ck.mask |= UbCityFine;
                    }
                    auto f = cornerOf.try_emplace(ck, uint32_t(r.glassVertices.size())).first;
                    if (f->second == r.glassVertices.size()) r.glassVertices.push_back({{v[j][0], v[j][1], v[j][2]}, plane, {ck.uv[0], ck.uv[1]}, ck.mask});
                    r.glassIndices.push_back(f->second);
                }
            }
            for (uint32_t g = 0; g < 2; ++g) {
                auto& chunk = chunks[g];
                auto& box = boxes[g];
                chunk.indexCount = uint32_t(g ? r.glassIndices.size() : r.solidIndices.size()) - chunk.firstIndex;
                if (!chunk.indexCount) continue;
                memcpy(chunk.lo, box.lo, 12);
                memcpy(chunk.hi, box.hi, 12);
                if (last[g] != none && r.chunks[last[g]].indexCount + chunk.indexCount <= 3 * 1500) {
                    auto& o = r.chunks[last[g]];
                    o.indexCount += chunk.indexCount;
                    for (int j = 0; j < 3; ++j) o.lo[j] = std::min(o.lo[j], box.lo[j]), o.hi[j] = std::max(o.hi[j], box.hi[j]);
                } else {
                    last[g] = uint32_t(r.chunks.size());
                    r.chunks.push_back(chunk);
                }
            }
        }
    }
    memcpy(r.lo, all.lo, 12);
    memcpy(r.hi, all.hi, 12);
    // each kind for itself, so that neighbours in view become one call
    std::stable_partition(r.chunks.begin(), r.chunks.end(), [](const UbCityChunk& c) { return !c.glass; });
    if (items.empty()) return r;
    r.nodes = widenTree(buildTree(items), 6144, r.top);
    r.triangles.reserve(T.size());
    r.shades.reserve(T.size());
    for (auto& i : items) r.triangles.push_back(T[i.id]), r.shades.push_back(S[i.id]);
    return r;
}
} // namespace city
