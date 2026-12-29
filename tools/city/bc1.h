// Pictures to BC1 with all mips. Values are fitted in gamma space, mips are averaged in linear light.
#pragma once
#include "texture.h"

namespace city {
struct Colour { float r = 0, g = 0, b = 0, a = 1; };

inline unsigned pack565(V v) { return unsigned(sat(v.x) * 31 + .5f) << 11 | unsigned(sat(v.y) * 63 + .5f) << 5 | unsigned(sat(v.z) * 31 + .5f); }
inline V unpack565(unsigned v) { return {float(v >> 11) / 31, float(v >> 5 & 63) / 63, float(v & 31) / 31}; }
inline float distance(V d) { return d.x * d.x + 2 * d.y * d.y + d.z * d.z; }

// mask: bit i set = pixel i is solid
inline uint64_t encodeBlock(const V px[16], unsigned mask) {
    if (!mask) return 0xffffffffull << 32; // both ends 0: three colour mode, index 3 = hole
    V lo{1, 1, 1}, hi{}, mean{};
    int n = 0;
    for (int i = 0; i < 16; ++i) if (mask >> i & 1) {
        lo = {std::min(lo.x, px[i].x), std::min(lo.y, px[i].y), std::min(lo.z, px[i].z)};
        hi = {std::max(hi.x, px[i].x), std::max(hi.y, px[i].y), std::max(hi.z, px[i].z)};
        mean = mean + px[i];
        ++n;
    }
    mean = mean * (1.f / n);
    const bool holes = mask != 0xffff;
    V span = hi - lo, axis = span.x > span.y && span.x > span.z ? V{1, 0, 0} : span.y > span.z ? V{0, 1, 0} : V{0, 0, 1};
    for (int k = 0; k < 2; ++k) {
        V a{};
        for (int i = 0; i < 16; ++i) if (mask >> i & 1) { V d = px[i] - mean; a = a + d * dot(d, axis); }
        if (dot(a, a) > 1e-14f) axis = unit(a);
    }
    float from = 0, to = 0;
    for (int i = 0; i < 16; ++i) if (mask >> i & 1) { float t = dot(px[i] - mean, axis); from = std::min(from, t); to = std::max(to, t); }
    V a = mean + axis * from, b = mean + axis * to;
    float best = 1e30f;
    uint64_t code = 0;
    for (int turn = 0; turn < 3; ++turn) {
        unsigned u = pack565(a), v = pack565(b);
        if (holes ? u > v : u < v) std::swap(u, v);
        if (u == v && !holes) { if (v) --v; else ++u; }
        V p = unpack565(u), q = unpack565(v), ramp[4] = {p, q, holes ? (p + q) * .5f : (p * 2 + q) * (1.f / 3), (p + q * 2) * (1.f / 3)};
        const float weight[4] = {1, 0, holes ? .5f : 2.f / 3, 1.f / 3};
        const int count = holes ? 3 : 4;
        float total = 0, xx = 0, yy = 0, xy = 0;
        V x{}, y{};
        uint32_t index = 0;
        for (int i = 0; i < 16; ++i) {
            if (!(mask >> i & 1)) { index |= 3u << i * 2; continue; }
            int id = 0;
            float d = 1e30f;
            for (int j = 0; j < count; ++j) { float e = distance(px[i] - ramp[j]); if (e < d) { d = e; id = j; } }
            index |= unsigned(id) << i * 2;
            total += d;
            float s = weight[id], t = 1 - s;
            xx += s * s; yy += t * t; xy += s * t;
            x = x + px[i] * s;
            y = y + px[i] * t;
        }
        if (total >= best) break;
        best = total;
        code = u | uint64_t(v) << 16 | uint64_t(index) << 32;
        float det = xx * yy - xy * xy;
        if (det < .01f) break;
        a = (x * yy - y * xy) * (1 / det);
        b = (y * xx - x * xy) * (1 / det);
    }
    return code;
}

// linear colours to a BC1 sRGB chain. holes: alpha below one half becomes a hole
inline std::vector<uint8_t> encode(std::vector<Colour> p, int w, int h, bool holes, int& mips) {
    static const auto table = [] { std::vector<float> t(4097); for (int i = 0; i <= 4096; ++i) t[i] = toGamma(i / 4096.f); return t; }();
    auto gamma = [](float v) { return v < .02f ? toGamma(std::max(v, 0.f)) : table[int(std::min(v, 1.f) * 4096 + .5f)]; };
    std::vector<uint8_t> out;
    for (mips = 0;; ++mips) {
        std::vector<V> g(p.size());
        for (size_t i = 0; i < p.size(); ++i) g[i] = {gamma(p[i].r), gamma(p[i].g), gamma(p[i].b)};
        for (int y = 0; y < h; y += 4)
            for (int x = 0; x < w; x += 4) {
                V px[16];
                unsigned mask = 0xffff;
                for (int i = 0; i < 16; ++i) {
                    size_t at = size_t(std::min(y + i / 4, h - 1)) * w + std::min(x + i % 4, w - 1);
                    px[i] = g[at];
                    if (holes && p[at].a < .5f) mask &= ~(1u << i);
                }
                uint64_t c = encodeBlock(px, mask);
                out.insert(out.end(), reinterpret_cast<uint8_t*>(&c), reinterpret_cast<uint8_t*>(&c) + 8);
            }
        if (w == 1 && h == 1) break;
        int nw = std::max(w / 2, 1), nh = std::max(h / 2, 1);
        std::vector<Colour> q(size_t(nw) * nh);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x) {
                Colour s{0, 0, 0, 0};
                float weight = 0;
                for (int j = 0; j < 4; ++j) {
                    auto& c = p[size_t(std::min(2 * y + j / 2, h - 1)) * w + std::min(2 * x + j % 2, w - 1)];
                    float k = holes ? c.a + 1e-4f : 1;
                    s.r += c.r * k; s.g += c.g * k; s.b += c.b * k; s.a += c.a / 4;
                    weight += k;
                }
                q[size_t(y) * nw + x] = {s.r / weight, s.g / weight, s.b / weight, s.a};
            }
        p.swap(q);
        w = nw;
        h = nh;
    }
    ++mips;
    return out;
}
} // namespace city
