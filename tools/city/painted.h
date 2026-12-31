// A reviewed layout for each painted or weakly reflecting facade.
// Only the names and rules live here. The player supplies the images.
#pragma once
#include "material.h"
#include <span>
#include <string_view>

namespace city {
// Half-open rectangles measured on the original atlas. Repeat at the
// pitch of the mullions. Don't fit the glass to shadows on its edges.
struct Grid {
    float left, top, right, bottom;
    int columns = 1;
    float dx = 0;
    int rows = 1;
    float dy = 0;
};

struct WindowMap {
    std::string_view material, texture;
    int width, height, channel, percent;
    bool cube;
    std::span<const Grid> panes;
};

#include "window_maps.inc"

inline const WindowMap* windowMap(std::string_view name) {
    for (auto& m : windowMaps) if (m.material == name) return &m;
    return nullptr;
}

inline std::vector<uint8_t> windowCoverage(const WindowMap& map, const Picture& p) {
    const int n = map.width > 1024 ? Pane::fine : Pane::size;
    // Large atlases can start at mip 1 in the texture cache.
    if (p.w < 128 || p.h < 128 || p.w > map.width || p.h > map.height || p.w*map.height != p.h*map.width ||
        p.p.size() != size_t(p.w) * p.h || map.panes.empty()) return {};
    std::vector<uint8_t> cells(n*n);
    // Integrate each straight edge over a mask texel. Bilinear sampling
    // adds another texel of falloff. Minification uses the area mips.
    auto extent = [](int i, float lo, float hi) {
        return std::max(0.f, std::min(float(i+1), hi) - std::max(float(i), lo));
    };
    const float u = float(n)/map.width, v = float(n)/map.height;
    for (auto& g : map.panes) for (int j = 0; j < g.rows; ++j) for (int i = 0; i < g.columns; ++i) {
        const float l = (g.left + i*g.dx)*u, r = (g.right + i*g.dx)*u;
        const float t = (g.top + j*g.dy)*v, b = (g.bottom + j*g.dy)*v;
        if (l < 0 || t < 0 || r > n || b > n || l >= r || t >= b) return {};
        for (int y = int(t); y < b; ++y) for (int x = int(l); x < r; ++x) {
            auto& c = cells[y*n+x];
            const float area = extent(x,l,r) * extent(y,t,b);
            c = std::max(c, uint8_t(area * map.percent * 2.55f + .5f));
        }
    }
    return cells;
}

inline std::vector<uint8_t> paintMask(const WindowMap& map, const Baked& b, const Graph& g) {
    const uint32_t flags = b.out.flags | g.flags;
    if (bool(flags & ReadsCube) != map.cube || flags & (Sky | SeeThrough | Doubtful | Glowing | Unlit) ||
        (!map.cube && (flags & Moving)) || b.channel != map.channel || b.out.uvAdd[0] || b.out.uvAdd[1]) return {};
    for (auto& node : g.nodes) if (node.tex && node.tex->path == map.texture) {
        auto& info = node.tex->info;
        if (info.w != map.width || info.h != map.height || info.mips.empty()) return {};
        // Some materials repeat the atlas several times per UV unit.
        // The bake estimates periods by subtraction and may round slightly.
        auto input = node.in[0];
        for (;;) {
            if (input.node < 0 || input.picks < 2 || input.pick[0] || input.pick[1] != 1) return {};
            auto& coord = g.nodes.at(input.node);
            if (coord.op == Graph::Coord && coord.channel == map.channel &&
                fabsf(coord.c[0]-b.out.uv[0]) < 1e-5f && fabsf(coord.c[1]-b.out.uv[1]) < 1e-5f)
                return windowCoverage(map, info.mips.front());
            if (coord.op != Graph::Mask || coord.in[0].node >= input.node) return {};
            input = coord.in[0];
        }
    }
    return {};
}

// This is a second filter, after the cube/geometry tests in glass.h.
// A reflective lift panel, wet floor or metal door must stay flat.
inline bool windowGlass(std::string_view name) {
    for (auto reject : {"floor", "water", "metal", "lift", "elevator", "roof", "door", "frost", "frame", "pipe", "vista_distance"})
        if (name.find(reject) != name.npos) return false;
    for (auto word : {"window", "glasswall", "storefront", "slantedbuilding", "skyscraper", "stbuildings", "facade"})
        if (name.find(word) != name.npos) return true;
    return name.starts_with("b_bd_") || name.starts_with("b_c_") || name.starts_with("b_r_") ||
           name.starts_with("b_i_") || name.starts_with("b_vista.");
}
} // namespace city
