// The prepared city on the processor: tree, ray, colour of a hit exactly as FORMAT.md describes it. For the preparation (brightness of the cube) and the test pictures.
#pragma once
#include "light.h"
#include "work.h"
namespace city {
struct Tri { V a, u, v; uint32_t inst, sec, prim; float side; }; // side: the sign of the volume when it is seen from the front, 0 = seen from both sides
struct Node { V lo, hi; uint32_t left, count; };
struct World {
    float front = -1; // found by drawing: with this sign the picture stays, with the other all houses are seen from inside
    Scene s;
    std::vector<Tri> tris;
    std::vector<Node> nodes;
    std::vector<std::vector<Picture>> pics;
    std::vector<float> size; // log2 of the instance's scale
    static inline thread_local const uint8_t* parts = nullptr; // which level parts are there (null: all)
    void build() {
        struct Box { V lo, hi; uint32_t i; };
        std::vector<Tri> t;
        std::vector<Box> b;
        for (uint32_t i = 0; i < s.instances.size(); ++i) {
            auto& o = s.instances[i];
            auto& m = s.meshes[o.mesh];
            auto at = [&](uint32_t v) { float* p = &s.positions[3 * size_t(m.firstVertex + v)]; float* q = o.place; return V{q[0] * p[0] + q[1] * p[1] + q[2] * p[2] + q[3], q[4] * p[0] + q[5] * p[1] + q[6] * p[2] + q[7], q[8] * p[0] + q[9] * p[1] + q[10] * p[2] + q[11]}; };
            float* q = o.place;
            V c0{q[0], q[4], q[8]}, c1{q[1], q[5], q[9]}, c2{q[2], q[6], q[10]};
            const float volume = dot(cross(c0, c1), c2);
            size.push_back(log2f(std::max(fabsf(volume), 1e-9f)) / 3);
            for (uint32_t k = 0; k < m.sections; ++k) {
                const uint32_t flags = s.materials[s.instanceMaterials[o.firstMaterial + k]].flags;
                if (flags & (SeeThrough | Sky)) continue;
                auto& c = s.sections[m.firstSection + k];
                for (uint32_t j = 0; j < c.triangles; ++j) {
                    V p[3];
                    for (int n = 0; n < 3; ++n) p[n] = at(s.indices[c.firstIndex + 3 * j + n]);
                    b.push_back({{std::min({p[0].x, p[1].x, p[2].x}), std::min({p[0].y, p[1].y, p[2].y}), std::min({p[0].z, p[1].z, p[2].z})}, {std::max({p[0].x, p[1].x, p[2].x}), std::max({p[0].y, p[1].y, p[2].y}), std::max({p[0].z, p[1].z, p[2].z})}, uint32_t(t.size())});
                    t.push_back({p[0], p[1] - p[0], p[2] - p[0], i, m.firstSection + k, j, flags & TwoSided ? 0.f : volume < 0 ? -front : front});
                }
            }
        }
        auto ax = [](V v, int k) { return k == 0 ? v.x : k == 1 ? v.y : v.z; };
        auto grow = [](V& lo, V& hi, V a, V c) { lo = {std::min(lo.x, a.x), std::min(lo.y, a.y), std::min(lo.z, a.z)}; hi = {std::max(hi.x, c.x), std::max(hi.y, c.y), std::max(hi.z, c.z)}; };
        nodes.resize(1);
        struct Job { uint32_t n, a, b; };
        std::vector<Job> st{{0, 0, uint32_t(b.size())}};
        while (!st.empty()) {
            Job w = st.back();
            st.pop_back();
            V lo{1e30f, 1e30f, 1e30f}, hi = lo * -1, cl = lo, ch = hi;
            for (uint32_t i = w.a; i < w.b; ++i) { grow(lo, hi, b[i].lo, b[i].hi); V c = b[i].lo + b[i].hi; grow(cl, ch, c, c); }
            Node nd{lo, hi, w.a, w.b - w.a};
            if (nd.count > 3) {
                float best = 1e38f;
                int axis = -1, cut = 0;
                for (int k = 0; k < 3; ++k) {
                    float range = ax(ch, k) - ax(cl, k);
                    if (range < 1e-3f) continue;
                    struct Bin { V lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f}; int n = 0; float area() const { V d = hi - lo; return n ? d.x * d.y + d.y * d.z + d.z * d.x : 0; } } bin[16], l, r;
                    float sc = 15.99f / range, right[16]{};
                    for (uint32_t i = w.a; i < w.b; ++i) { auto& q = bin[std::clamp(int((ax(b[i].lo, k) + ax(b[i].hi, k) - ax(cl, k)) * sc), 0, 15)]; grow(q.lo, q.hi, b[i].lo, b[i].hi); ++q.n; }
                    for (int i = 15; i; --i) { grow(r.lo, r.hi, bin[i].lo, bin[i].hi); r.n += bin[i].n; right[i] = r.area() * r.n; }
                    for (int i = 0; i < 15; ++i) { grow(l.lo, l.hi, bin[i].lo, bin[i].hi); l.n += bin[i].n; float c = l.area() * l.n + right[i + 1]; if (l.n && l.n < int(nd.count) && c < best) best = c, axis = k, cut = i; }
                }
                if (axis >= 0) {
                    float sc = 15.99f / (ax(ch, axis) - ax(cl, axis));
                    auto mid = uint32_t(std::partition(b.begin() + w.a, b.begin() + w.b, [&](const Box& q) { return std::clamp(int((ax(q.lo, axis) + ax(q.hi, axis) - ax(cl, axis)) * sc), 0, 15) <= cut; }) - b.begin());
                    if (mid > w.a && mid < w.b) {
                        nd.left = uint32_t(nodes.size());
                        nd.count = 0;
                        st.push_back({nd.left, w.a, mid});
                        st.push_back({nd.left + 1, mid, w.b});
                        nodes.resize(nodes.size() + 2);
                    }
                }
            }
            nodes[w.n] = nd;
        }
        for (auto& q : b) tris.push_back(t[q.i]);
        pics.resize(s.textures.size());
        parallel(pics.size(), [&](size_t i) {
            auto& x = s.textures[i];
            if (x.kind == 3) return; // read as it is
            size_t at = x.offset;
            for (uint32_t k = 0; k < x.mips; ++k) {
                int w = std::max(x.w >> k, 1u), h = std::max(x.h >> k, 1u);
                size_t n = size_t((w + 3) / 4) * ((h + 3) / 4) * (x.kind == 4 ? 16 : 8);
                if (x.kind != 4) pics[i].push_back(decodeMip("PF_DXT1", Bytes(s.texels).subspan(at, n), w, h));
                else {
                    Picture p{w, h, std::vector<Pixel>(size_t(w) * h)};
                    for (int y = 0; y < h; y += 4)
                        for (int z = 0; z < w; z += 4) {
                            Pixel q[16];
                            decodeBlock7(&s.texels[at + size_t(y / 4 * ((w + 3) / 4) + z / 4) * 16], q);
                            for (int j = 0; j < 16; ++j) if (y + j / 4 < h && z + j % 4 < w) p.p[size_t(y + j / 4) * w + z + j % 4] = q[j];
                        }
                    pics[i].push_back(std::move(p));
                }
                at += n;
            }
        });
    }
    Colour sample(uint32_t t, float u, float v, float lod, bool clamp) const {
        static const auto lin = [] { std::array<float, 256> a; for (int i = 0; i < 256; ++i) a[i] = toLinear(i / 255.f); return a; }();
        auto& m = pics[t];
        auto level = [&](int k) {
            auto& p = m[std::clamp(k, 0, int(m.size()) - 1)];
            float x = u * p.w - .5f, y = v * p.h - .5f;
            int i = int(floorf(x)), j = int(floorf(y));
            float fx = x - i, fy = y - j;
            Colour c{0, 0, 0, 0};
            for (int q = 0; q < 4; ++q) {
                int a = i + (q & 1), b = j + (q >> 1);
                if (clamp) a = std::clamp(a, 0, p.w - 1), b = std::clamp(b, 0, p.h - 1);
                else a = ((a % p.w) + p.w) % p.w, b = ((b % p.h) + p.h) % p.h;
                float w = (q & 1 ? fx : 1 - fx) * (q >> 1 ? fy : 1 - fy);
                auto e = p.p[size_t(b) * p.w + a];
                c.r += lin[e.r] * w; c.g += lin[e.g] * w; c.b += lin[e.b] * w; c.a += e.a / 255.f * w;
            }
            return c;
        };
        lod = std::clamp(lod, 0.f, float(m.size() - 1));
        int k = int(lod);
        float f = lod - k;
        Colour a = level(k), b = f > 0 ? level(k + 1) : a;
        return {a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f, a.a + (b.a - a.a) * f};
    }
    struct Hit { float t; uint32_t tri; float u, v; };
    bool solid(const Hit& h) const {
        auto& t = tris[h.tri];
        auto& o = s.instances[t.inst];
        auto& m = s.materials[s.instanceMaterials[o.firstMaterial + t.sec - s.meshes[o.mesh].firstSection]];
        if (!(m.flags & CutOut) || m.colour == none) return true;
        const Vertex* q[3];
        corners(t, q);
        float a = 1 - h.u - h.v, u = q[0]->u * a + q[1]->u * h.u + q[2]->u * h.v, v = q[0]->v * a + q[1]->v * h.u + q[2]->v * h.v;
        return sample(m.colour, u * m.uv[0] + m.uvAdd[0], v * m.uv[1] + m.uvAdd[1], 0, false).a >= .5f;
    }
    void corners(const Tri& t, const Vertex* q[3], uint32_t* local = nullptr) const {
        auto& m = s.meshes[s.instances[t.inst].mesh];
        for (int k = 0; k < 3; ++k) { uint32_t i = s.indices[s.sections[t.sec].firstIndex + 3 * t.prim + k]; q[k] = &s.vertices[m.firstVertex + i]; if (local) local[k] = i; }
    }
    bool trace(V o, V d, Hit& h) const {
        auto inv = [](float f) { return 1 / (fabsf(f) < 1e-12f ? 1e-12f : f); };
        V n{inv(d.x), inv(d.y), inv(d.z)};
        uint32_t stack[64];
        int top = 0;
        stack[top++] = 0;
        h.t = 1e30f;
        h.tri = none;
        if (tris.empty()) return false;
        auto enter = [&](const Node& b) {
            V a = (b.lo - o) * n, c = (b.hi - o) * n;
            float x = std::max({std::min(a.x, c.x), std::min(a.y, c.y), std::min(a.z, c.z), 0.f}), y = std::min({std::max(a.x, c.x), std::max(a.y, c.y), std::max(a.z, c.z), h.t});
            return x <= y ? x : 1e31f;
        };
        while (top) {
            auto& nd = nodes[stack[--top]];
            if (nd.count) {
                for (uint32_t i = nd.left; i < nd.left + nd.count; ++i) {
                    auto& t = tris[i];
                    if (parts && !parts[s.instances[t.inst].part]) continue;
                    V p = cross(d, t.v);
                    float det = dot(t.u, p);
                    if (fabsf(det) < 1e-9f || det * t.side < 0) continue; // the game does not draw the back of a surface
                    V w = o - t.a;
                    float u = dot(w, p) / det;
                    if (u < 0 || u > 1) continue;
                    V r = cross(w, t.u);
                    float v = dot(d, r) / det;
                    if (v < 0 || u + v > 1) continue;
                    float x = dot(t.v, r) / det;
                    if (x < .05f || x >= h.t) continue;
                    Hit q{x, i, u, v};
                    if (solid(q)) h = q;
                }
                continue;
            }
            float a = enter(nodes[nd.left]), b = enter(nodes[nd.left + 1]);
            uint32_t first = nd.left, later = nd.left + 1;
            if (b < a) std::swap(a, b), std::swap(first, later);
            if (b < 1e30f) stack[top++] = later;
            if (a < 1e30f) stack[top++] = first;
        }
        return h.tri != none;
    }
    // is there a pane at this place? Read the way FORMAT.md asks for: linear filter, next smaller size, anything above 0
    float coverage(const Hit& h, V d, float cone, bool extra = false) const {
        auto& t = tris[h.tri];
        auto& o = s.instances[t.inst];
        const uint32_t material = s.instanceMaterials[o.firstMaterial + t.sec - s.meshes[o.mesh].firstSection];
        if (material >= s.panes.size()) return s.materials[material].flags & Glass ? 1.f : 0.f;
        auto& p = s.panes[material];
        if (p.kind != Pane::Masked) return p.kind == Pane::Everywhere ? 1.f : 0.f;
        auto& m = s.materials[material];
        const Vertex* q[3];
        corners(t, q);
        const float a = 1 - h.u - h.v, slope = std::max(fabsf(dot(unit(cross(t.u, t.v)), d)), .02f);
        const float u = (q[0]->u * a + q[1]->u * h.u + q[2]->u * h.v) * m.uv[0] + m.uvAdd[0], v = (q[0]->v * a + q[1]->v * h.u + q[2]->v * h.v) * m.uv[1] + m.uvAdd[1];
        const float width = exp2f(log2f(h.t * cone / slope) - size[t.inst] + s.sections[t.sec].density) * std::max(m.uv[0], m.uv[1]);
        const float lodf = std::clamp(log2f(std::max(width * Pane::size, 1e-6f)), 0.f, float(Pane::mips-1));
        if ((p.flags & Pane::Painted) || (extra && (p.flags & Pane::Boost))) {
            if (fabsf(unit(cross(t.u,t.v)).z) >= .2f || (o.lightTexture == none && o.firstLight == none)) return 0;
            float s0 = u, t0 = v, lod = lodf;
            size_t layer = size_t(p.layer) + ((p.flags & Pane::Boost) ? 1 : 0);
            if (p.flags & Pane::Fine) {
                const float a0 = (u-floorf(u))*Pane::tiles, b0 = (v-floorf(v))*Pane::tiles;
                // A tiny negative UV can round up to exactly one after wrapping.
                layer += int(a0)%Pane::tiles + (int(b0)%Pane::tiles)*Pane::tiles;
                s0 = (Pane::border + (a0-floorf(a0))*Pane::inner)/Pane::size;
                t0 = (Pane::border + (b0-floorf(b0))*Pane::inner)/Pane::size;
                lod = std::clamp(log2f(std::max(width*Pane::fine,1e-6f)),0.f,5.f);
            }
            auto tap = [&](int level) {
                const int n = int(Pane::size) >> level;
                size_t at = layer * Pane::bytes;
                for (int k = 0; k < level; ++k) at += (size_t(Pane::size) >> k) * (Pane::size >> k);
                int i = int(floorf(s0*n - .5f)), j = int(floorf(t0*n - .5f));
                float x = s0*n - .5f - i, y = t0*n - .5f - j, sum = 0;
                for (int k = 0; k < 4; ++k) {
                    unsigned a = unsigned(i + (k & 1)) & (n-1), b = unsigned(j + (k >> 1)) & (n-1);
                    sum += (k & 1 ? x : 1-x) * (k >> 1 ? y : 1-y) * s.paneTexels[at + b*n + a];
                }
                return sum / 255.f;
            };
            const int l = int(lod);
            const float open = std::lerp(tap(l),tap(int(ceilf(lod))),lod-l);
            return roundf(63 * open) / 63;
        }
        const int lod = std::max(Pane::cubeLod, int(ceilf(lodf))), n = int(Pane::size) >> lod;
        size_t at = size_t(p.layer) * Pane::bytes;
        for (int k = 0; k < lod; ++k) at += (size_t(Pane::size) >> k) * (Pane::size >> k);
        const int i = int(floorf(u * n - .5f)), j = int(floorf(v * n - .5f));
        const float x = u * n - .5f - i, y = v * n - .5f - j; // the card counts a texel from a weight of 1/256 on
        for (int k = 0; k < 4; ++k) if ((k & 1 ? x : 1 - x) * (k >> 1 ? y : 1 - y) >= 1 / 256.f && s.paneTexels[at + size_t((((j + (k >> 1)) % n) + n) % n) * n + (((i + (k & 1)) % n) + n) % n]) return true;
        return false;
    }
    bool pane(const Hit& h, V d, float cone) const { return coverage(h, d, cone) > 0; }
    // seen: what the mirror shows instead of the chapter's cube
    V shade(const Hit& h, V d, float cone, uint32_t& material, const V* seen = nullptr) const {
        auto& t = tris[h.tri];
        auto& o = s.instances[t.inst];
        auto& mesh = s.meshes[o.mesh];
        material = s.instanceMaterials[o.firstMaterial + t.sec - mesh.firstSection];
        auto& m = s.materials[material];
        auto& c = s.sections[t.sec];
        const Vertex* q[3];
        uint32_t local[3];
        corners(t, q, local);
        float a = 1 - h.u - h.v;
        auto mix = [&](float x, float y, float z) { return x * a + y * h.u + z * h.v; };
        float slope = std::max(fabsf(dot(unit(cross(t.u, t.v)), d)), .1f);
        float foot = log2f(h.t * cone / sqrtf(slope)) - size[t.inst];
        float u = mix(q[0]->u, q[1]->u, q[2]->u) * m.uv[0] + m.uvAdd[0], v = mix(q[0]->v, q[1]->v, q[2]->v) * m.uv[1] + m.uvAdd[1];
        auto tex = [&](uint32_t id) { auto& x = s.textures[id]; Colour k = sample(id, u, v, foot + c.density + m.uvDensity + .5f * log2f(float(x.w) * x.h), false); return V{k.r, k.g, k.b}; };
        V col{m.tint[0], m.tint[1], m.tint[2]}, glow{m.glowTint[0], m.glowTint[1], m.glowTint[2]}, light{o.light[0], o.light[1], o.light[2]};
        if (m.colour != none) col = col * tex(m.colour);
        if (m.glow != none) glow = glow * tex(m.glow);
        if (o.lightTexture != none) {
            auto& x = s.textures[o.lightTexture];
            float lu = mix(q[0]->lu, q[1]->lu, q[2]->lu) / 65535 * o.lightUV[0] + o.lightUV[2], lv = mix(q[0]->lv, q[1]->lv, q[2]->lv) / 65535 * o.lightUV[1] + o.lightUV[3];
            Colour k = sample(o.lightTexture, lu, lv, foot + c.lightDensity + .5f * log2f(std::max(o.lightUV[0] * o.lightUV[1] * x.w * x.h, 1e-9f)), true);
            light = light * V{k.r, k.g, k.b};
        } else if (o.firstLight != none) {
            V l[3];
            for (int k = 0; k < 3; ++k) l[k] = unpackLight(s.vertexLight[o.firstLight + local[k]]);
            light = l[0] * a + l[1] * h.u + l[2] * h.v;
        }
        if (auto& r = s.mirrors[material]; r.tint[0] + r.tint[1] + r.tint[2] > 0 && (seen || s.environment[0].cubeTexture != none)) {
            V n = unit(cross(t.u, t.v));
            float cosine = dot(n, d);
            if (cosine > 0) n = n * -1; else cosine = -cosine;
            V back = d + n * (2 * cosine), side = cross(n, V{0, 0, 1});
            side = dot(side, side) > 1e-4f ? unit(side) : V{1, 0, 0};
            V see = seen ? *seen : around(s.environment[0].cubeTexture, V{dot(back, side), dot(back, cross(n, side)), dot(back, n)}); // the game's glass reads its cube with the vector in the wall's own directions
            float k = r.facing + (r.edge - r.facing) * powf(1 - std::min(cosine, 1.f), r.power);
            auto answer = [&](float x, float rest) { return k * (x * (1 - r.bright) + powf(x, 6) * r.bright) - rest; };
            V add = V{r.tint[0], r.tint[1], r.tint[2]} * V{answer(see.x, r.rest[0]), answer(see.y, r.rest[1]), answer(see.z, r.rest[2])};
            if (r.texture != none) add = add * tex(r.texture);
            V& to = r.glow ? glow : col;
            to = to + add;
            to = {std::max(to.x, 0.f), std::max(to.y, 0.f), std::max(to.z, 0.f)};
        }
        if (m.flags & Unlit) light = {};
        return col * light + glow;
    }
    // a picture of all directions
    V around(uint32_t number, V d) const {
        auto& x = s.textures[number];
        float u = (atan2f(d.y, d.x) / 6.2831853f + .5f) * x.w - .5f, v = acosf(std::clamp(d.z, -1.f, 1.f)) / 3.14159265f * x.h - .5f;
        int i = int(floorf(u)), j = int(floorf(v));
        V c{};
        for (int q = 0; q < 4; ++q) {
            uint32_t a = uint32_t(i + (q & 1) + int(x.w)) % x.w, b = uint32_t(std::clamp(j + (q >> 1), 0, int(x.h) - 1)), t;
            memcpy(&t, &s.texels[x.offset + 4 * (size_t(b) * x.w + a)], 4);
            c = c + unpackLight(t) * ((q & 1 ? u - i : 1 - u + i) * (q >> 1 ? v - j : 1 - v + j));
        }
        return c;
    }
    V sky(V d) const {
        auto& e = s.environment[0];
        if (e.skyTexture == none) { float t = sat(d.z * 1.6f); return V{.5f, .69f, .89f} * (1 - t) + V{.05f, .21f, .69f} * t; }
        return around(e.skyTexture, d) * V{e.skyScale[0], e.skyScale[1], e.skyScale[2]};
    }
    // what the game adds for the sun haze between the eye and a point at distance t
    V haze(V o, V d, float t) const {
        auto& e = s.environment[0];
        if (e.hazeMultiplier <= 0) return {};
        t = std::min(t, 65535.f);
        V sun = unit(V{e.hazeSun[0], e.hazeSun[1], e.hazeSun[2]} - o);
        float angle = powf(std::clamp((dot(sun, d) + e.hazeAngleStart) / (1 + e.hazeAngleStart), 0.f, e.hazeAngleClamp), e.hazeAngleCurve);
        float k = angle * std::clamp(powf(t / e.hazeDivider, e.hazeDistanceCurve), 0.f, 500.f), top = t > e.hazeFarDistance ? e.hazeFar : e.hazeNear;
        auto one = [&](float c) { return e.hazeMultiplier * std::clamp(k * c, e.hazeLow, top); };
        return {one(e.hazeColour[0]), one(e.hazeColour[1]), one(e.hazeColour[2])};
    }
    // The chapter's cube is a picture of the same city, taken in the editor and cut off at white. Which factor brings this file's light to its brightness?
    // The sky overhead is in both, it is never cut off and does not depend on the place or on the loaded parts.
    float matchCube() const {
        auto& e = s.environment[0];
        if (e.cubeTexture == none || e.skyTexture == none) return 1;
        std::vector<float> cube, own;
        auto light = [](V c) { return c.x * .2126f + c.y * .7152f + c.z * .0722f; };
        for (int k = 0; k < 4096; ++k) {
            float z = 1 - .18f * (k + .5f) / 4096, a = 2.3999632f * k, r = sqrtf(1 - z * z); // 35 degrees around the top
            V d{r * cosf(a), r * sinf(a), z};
            cube.push_back(light(around(e.cubeTexture, V{d.x, -d.z, d.y})));
            own.push_back(light(sky(d))); // the cubes show no sun haze
        }
        for (auto* v : {&cube, &own}) std::nth_element(v->begin(), v->begin() + 2048, v->end());
        return own[2048] > 1e-4f ? cube[2048] / own[2048] : 1;
    }
    V look(V o, V d, float cone, Hit& h, uint32_t& material) const {
        if (trace(o, d, h)) return shade(h, d, cone, material) + haze(o, d, h.t);
        return sky(d) + haze(o, d, 65535);
    }
};
} // namespace city
