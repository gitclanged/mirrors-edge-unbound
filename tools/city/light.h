// The game's three-direction light, merged for the flat surface: one BC1 texture per light map set, one packed colour per vertex.
#pragma once
#include "bc1.h"
#include "format.h"

namespace city {
inline uint32_t packLight(V c) { // R9G9B9E5
    auto lim = [](float v) { return std::clamp(v, 0.f, 65408.f); };
    c = {lim(c.x), lim(c.y), lim(c.z)};
    float top = std::max({c.x, c.y, c.z, 1.5259e-5f});
    int e = std::max(-16, int(floorf(log2f(top)))) + 16;
    float d = exp2f(float(e - 24));
    if (int(top / d + .5f) == 512) { d *= 2; ++e; }
    return uint32_t(c.x / d + .5f) | uint32_t(c.y / d + .5f) << 9 | uint32_t(c.z / d + .5f) << 18 | uint32_t(e) << 27;
}
inline V unpackLight(uint32_t v) {
    float d = exp2f(float(int(v >> 27) - 24));
    return {float(v & 511) * d, float(v >> 9 & 511) * d, float(v >> 18 & 511) * d};
}
inline const std::array<float, 256>& stored() { // stored light byte to linear
    static const auto t = [] { std::array<float, 256> a; for (int i = 0; i < 256; ++i) a[i] = powf(i / 255.f, 2.2f); return a; }();
    return t;
}
constexpr float flat = 1.f / 3; // square of the angle between the surface and each of the three directions

inline void vertexLight(const Light& l, const std::vector<uint32_t>& source, std::vector<uint32_t>& out) {
    auto& t = stored();
    size_t n = l.samples.size() / 12;
    for (size_t i : source) {
        V c{};
        if (i < n) for (int k = 0; k < 3; ++k) {
            auto* q = l.samples.data() + 12 * i + 4 * k;
            c = c + V{t[q[2]], t[q[1]], t[q[0]]} * l.scale[k];
        }
        out.push_back(packLight(c * flat));
    }
}

// BC7 mode 6: one line of 16 steps between two ends of 8 bits. Light needs it: in BC1 the shaded side of a sunlit wall gets coloured patches.
inline void encodeBlock7(const V px[16], uint8_t out[16]) {
    V mean{}, lo{1, 1, 1}, hi{};
    for (int i = 0; i < 16; ++i) {
        mean = mean + px[i];
        lo = {std::min(lo.x, px[i].x), std::min(lo.y, px[i].y), std::min(lo.z, px[i].z)};
        hi = {std::max(hi.x, px[i].x), std::max(hi.y, px[i].y), std::max(hi.z, px[i].z)};
    }
    mean = mean * (1 / 16.f);
    V span = hi - lo, axis = span.x > span.y && span.x > span.z ? V{1, 0, 0} : span.y > span.z ? V{0, 1, 0} : V{0, 0, 1};
    for (int k = 0; k < 3; ++k) {
        V a{};
        for (int i = 0; i < 16; ++i) { V d = px[i] - mean; a = a + d * dot(d, axis); }
        if (dot(a, a) > 1e-14f) axis = unit(a);
    }
    float from = 0, to = 0;
    for (int i = 0; i < 16; ++i) { float t = dot(px[i] - mean, axis); from = std::min(from, t); to = std::max(to, t); }
    V end[2] = {mean + axis * from, mean + axis * to};
    static constexpr int weight[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    int e[2][3], low[2], id[16];
    for (int turn = 0; turn < 2; ++turn) {
        for (int k = 0; k < 2; ++k) { // the lowest bit is shared by the three channels
            float c[3] = {sat(end[k].x) * 255, sat(end[k].y) * 255, sat(end[k].z) * 255}, best = 1e30f;
            for (int p = 0; p < 2; ++p) {
                int q[3];
                float err = 0;
                for (int j = 0; j < 3; ++j) { q[j] = std::clamp(int((c[j] - p) / 2 + .5f), 0, 127); float d = q[j] * 2 + p - c[j]; err += d * d; }
                if (err < best) { best = err; low[k] = p; std::copy_n(q, 3, e[k]); }
            }
        }
        V a{(e[0][0] * 2 + low[0]) / 255.f, (e[0][1] * 2 + low[0]) / 255.f, (e[0][2] * 2 + low[0]) / 255.f}, b{(e[1][0] * 2 + low[1]) / 255.f, (e[1][1] * 2 + low[1]) / 255.f, (e[1][2] * 2 + low[1]) / 255.f}, d = b - a;
        float len = dot(d, d), xx = 0, yy = 0, xy = 0;
        V x{}, y{};
        for (int i = 0; i < 16; ++i) {
            float t = len > 0 ? sat(dot(px[i] - a, d) / len) : 0;
            id[i] = int(t * 15 + .5f);
            float w = weight[id[i]] / 64.f, v = 1 - w;
            xx += v * v; yy += w * w; xy += v * w;
            x = x + px[i] * v;
            y = y + px[i] * w;
        }
        float det = xx * yy - xy * xy;
        if (turn || det < .01f) break;
        end[0] = (x * yy - y * xy) * (1 / det);
        end[1] = (y * xx - x * xy) * (1 / det);
    }
    if (id[0] > 7) { // the first index has only three bits
        std::swap(e[0], e[1]);
        std::swap(low[0], low[1]);
        for (int& i : id) i = 15 - i;
    }
    memset(out, 0, 16);
    int at = 0;
    auto put = [&](unsigned v, int bits) { for (int i = 0; i < bits; ++i, ++at) out[at >> 3] |= uint8_t((v >> i & 1) << (at & 7)); };
    put(1u << 6, 7);
    for (int j = 0; j < 3; ++j) { put(e[0][j], 7); put(e[1][j], 7); }
    put(127, 7); put(127, 7);
    put(low[0], 1); put(low[1], 1);
    for (int i = 0; i < 16; ++i) put(id[i], i ? 4 : 3);
}
inline void decodeBlock7(const uint8_t* in, Pixel out[16]) { // only what encodeBlock7 writes
    int at = 7;
    auto get = [&](int bits) { unsigned v = 0; for (int i = 0; i < bits; ++i, ++at) v |= unsigned(in[at >> 3] >> (at & 7) & 1) << i; return v; };
    unsigned e[2][4];
    for (int j = 0; j < 4; ++j) for (int k = 0; k < 2; ++k) e[k][j] = get(7) << 1;
    for (int k = 0; k < 2; ++k) { unsigned p = get(1); for (unsigned& v : e[k]) v |= p; }
    static constexpr int weight[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    for (int i = 0; i < 16; ++i) { int w = weight[get(i ? 4 : 3)]; auto m = [&](int j) { return uint8_t(((64 - w) * e[0][j] + w * e[1][j] + 32) >> 6); }; out[i] = {m(0), m(1), m(2), 255}; }
}
inline std::vector<uint8_t> encodeLight(std::vector<Colour> p, int w, int h, int mips) {
    std::vector<uint8_t> out;
    for (int m = 0; m < mips; ++m) {
        for (int y = 0; y < h; y += 4)
            for (int x = 0; x < w; x += 4) {
                V px[16];
                for (int i = 0; i < 16; ++i) { auto& c = p[size_t(std::min(y + i / 4, h - 1)) * w + std::min(x + i % 4, w - 1)]; px[i] = {toGamma(sat(c.r)), toGamma(sat(c.g)), toGamma(sat(c.b))}; }
                out.resize(out.size() + 16);
                encodeBlock7(px, &out[out.size() - 16]);
            }
        int nw = std::max(w / 2, 1), nh = std::max(h / 2, 1);
        std::vector<Colour> q(size_t(nw) * nh);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x) {
                Colour s{};
                for (int j = 0; j < 4; ++j) { auto& c = p[size_t(std::min(2 * y + j / 2, h - 1)) * w + std::min(2 * x + j % 2, w - 1)]; s.r += c.r / 4; s.g += c.g / 4; s.b += c.b / 4; }
                q[size_t(y) * nw + x] = s;
            }
        p.swap(q);
        w = nw;
        h = nh;
    }
    return out;
}

struct LightSet { // one set of three textures and everybody who uses it
    const Package* pkg;
    std::array<int, 3> ids;
    std::vector<std::pair<uint32_t, Light>> users;
    std::vector<V> factor;
    std::vector<uint8_t> texels;
    int w = 0, h = 0, mips = 0;
    std::string error;
    void build(Library& lib) {
        std::array<TextureInfo, 3> t;
        for (int k = 0; k < 3; ++k) {
            t[k] = readTexture(lib, *pkg, ids[k], 4096, false);
            if (!t[k].error.empty()) { error = t[k].error; return; }
        }
        w = t[0].mips[0].w;
        h = t[0].mips[0].h;
        for (auto& x : t) if (x.mips[0].w != w || x.mips[0].h != h) { error = "light maps of different size"; return; }
        auto& lin = stored();
        std::vector<Colour> p(size_t(w) * h);
        for (auto& [who, l] : users) {
            int x0 = std::clamp(int(floorf(l.add.x * w / 4)) * 4, 0, w), x1 = std::clamp(int(ceilf((l.add.x + l.mul.x) * w / 4 - .01f)) * 4, 0, w);
            int y0 = std::clamp(int(floorf(l.add.y * h / 4)) * 4, 0, h), y1 = std::clamp(int(ceilf((l.add.y + l.mul.y) * h / 4 - .01f)) * 4, 0, h);
            V top{1e-4f, 1e-4f, 1e-4f};
            for (int turn = 0; turn < 2; ++turn)
                for (int y = y0; y < y1; ++y)
                    for (int x = x0; x < x1; ++x) {
                        size_t at = size_t(y) * w + x;
                        V c{};
                        for (int k = 0; k < 3; ++k) { auto& q = t[k].mips[0].p[at]; c = c + V{lin[q.r], lin[q.g], lin[q.b]} * l.scale[k]; }
                        c = c * flat;
                        if (!turn) top = {std::max(top.x, c.x), std::max(top.y, c.y), std::max(top.z, c.z)};
                        else p[at] = {c.x / top.x, c.y / top.y, c.z / top.z};
                    }
            factor.push_back(top);
        }
        mips = std::min(w, h) >= 32 ? 4 : 1; // further down neighbours would run into each other
        texels = encodeLight(std::move(p), w, h, mips);
    }
};
} // namespace city
