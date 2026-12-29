// Which surfaces get rays, and where: made-up formulas go through the judgement of tools/city, and the mask is read as the card reads it.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../tools/city/glass.h"
#include <random>
using namespace city;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

namespace {
using G = Graph;
struct Formula {
    Materials::Built m;
    Baked own;
    G& g = m.g;
    Formula() { own.out.uv[0] = own.out.uv[1] = 1; own.fineW = own.fineH = 4; }
    G::In all(int node) { G::In r; r.node = node; r.picks = g.nodes[node].n; for (int k = 0; k < r.picks; ++k) r.pick[k] = uint8_t(k); return r; }
    int add(G::Op op, std::vector<int> in, int n, std::vector<float> c = {}) { G::Node d; d.op = op; d.n = n; for (size_t k = 0; k < in.size(); ++k) d.in[k] = all(in[k]); for (size_t k = 0; k < c.size(); ++k) d.c[k] = c[k]; g.nodes.push_back(d); return int(g.nodes.size()) - 1; }
    int cube() { const int q = add(G::Const, {}, 3, { .5f, .5f, .5f }); g.cityCubes.push_back(q); return q; }
    int coord(float times = 1, int channel = 0) { const int q = add(G::Coord, {}, 2, { times, times }); g.nodes[q].channel = channel; return q; }
    // a picture with these columns, bright or not
    int picture(int at, std::vector<int> columns, bool clamp = false) {
        auto t = std::make_shared<Loaded2D>();
        const int w = int(columns.size());
        for (int size = w; size; size /= 2) {
            Picture p{ size, size, std::vector<Pixel>(size_t(size) * size) };
            for (int i = 0; i < size * size; ++i) { int sum = 0; for (int k = 0; k < w / size; ++k) sum += columns[i % size * (w / size) + k]; const auto v = uint8_t(sum * size / w); p.p[i] = { v, v, v, 255 }; }
            t->info.mips.push_back(p);
        }
        t->info.w = t->info.h = w; t->info.clampX = clamp;
        for (auto& c : t->curve) for (int i = 0; i < 256; ++i) c[i] = i / 255.f;
        const int q = add(G::Sample, { at }, 4); g.nodes[q].tex = t; return q;
    }
    void glow(int node) { auto& o = m.out[Materials::Built::Glow]; o.in = all(node); o.in.picks = std::min(o.in.picks, 3); o.used = true; }
    Pane judge(std::vector<uint8_t>& mask, float cm = 400, float flat = 1e6f) { auto s = city::judge(m, own); uint32_t layers = 0; mask.clear(); return paneOf(s, s.glass(flat, cm), layers, mask); }
};
// the largest size of the mask at this place, filtered with the card's 8 bits
bool open(const std::vector<uint8_t>& mask, float u, float v) {
    const float x = u * 64 - .5f, y = v * 64 - .5f; const int i = int(floorf(x)), j = int(floorf(y));
    for (int k = 0; k < 4; ++k) if ((k & 1 ? x - i : 1 - x + i) * (k >> 1 ? y - j : 1 - y + j) >= 1 / 256.f && mask[size_t((j + (k >> 1) + 64) % 64) * 64 + (i + (k & 1) + 64) % 64]) return true;
    return false;
}
}

int main() {
    std::vector<uint8_t> mask;
    std::mt19937 random(1);
    auto real = [&] { return float(random() & 0xffffff) / 16777216.f; };
    { // a small picture shines between its texels too, also over its edge
        Formula f; const int c = f.cube(); f.glow(f.add(G::Mul, { f.picture(f.coord(), { 255, 0, 0, 0 }), c }, 3));
        const Pane p = f.judge(mask); CHECK(p.kind == Pane::Masked);
        size_t rays = 0;
        for (int k = 0; k < 200000; ++k) {
            const float u = real(), x = u * 4 - .5f, away = std::min(fabsf(x), fabsf(x - 4)), bright = std::max(1 - away, 0.f);
            const bool ray = open(mask, u, real()); rays += ray;
            CHECK(ray || shown(bright * 5 * .6f) * 255 < paneStep);
        }
        CHECK(rays < 140000);                                               // and the rest of the wall gets none
    }
    { Formula f; const int c = f.cube(); f.glow(f.add(G::Mul, { f.picture(f.coord(1.01f), { 255, 0, 0, 0 }), c }, 3)); CHECK(f.judge(mask).kind == Pane::Everywhere); }      // drifts away from the mask, repeat by repeat
    { std::vector<int> line(1024); line[100] = 255; Formula f; f.own.fineW = 1024; const int c = f.cube(); f.glow(f.add(G::Mul, { f.picture(f.coord(1.01f), line), c }, 3)); CHECK(f.judge(mask, 1e5f, 1e9f).kind == Pane::Everywhere); } // also a line too thin to be found by trying
    { Formula f; const int c = f.cube(); f.glow(f.add(G::Mul, { f.picture(f.coord(2), { 255, 0, 0, 0 }), c }, 3)); CHECK(f.judge(mask).kind == Pane::Masked); }
    { Formula f; const int c = f.cube(); f.glow(f.add(G::Mul, { f.picture(f.coord(), { 255, 0, 0, 0 }, true), c }, 3)); CHECK(f.judge(mask).kind == Pane::Everywhere); }      // does not repeat at all
    { // the place itself decides, without a picture: only a third of the first repeat shines
        Formula f; const int c = f.cube(), one = f.add(G::Const, {}, 2, { 1, 1 }); f.glow(f.add(G::Mul, { c, f.add(G::Clamp, { f.add(G::Sub, { one, f.coord(3) }, 2), f.add(G::Const, {}, 2), one }, 2) }, 1)); CHECK(f.judge(mask).kind == Pane::Everywhere);
    }
    { // shines only for an eye above it
        Formula f; const int c = f.cube(), eye = f.add(G::Const, {}, 3, { .5f, 0, .7071f }); f.g.eyes.push_back(eye);
        const int up = f.add(G::Mask, { eye }, 1); f.g.nodes[up].in[0].pick[0] = 1; f.g.nodes[up].in[0].picks = 1;
        f.glow(f.add(G::Mul, { f.picture(f.coord(), { 255, 0, 0, 0 }), f.add(G::Mul, { c, f.add(G::Clamp, { up, f.add(G::Const, {}, 1, { 0 }), f.add(G::Const, {}, 1, { 1 }) }, 1) }, 3) }, 3));
        // the picks of a single value are the same for all three
        CHECK(f.judge(mask).kind == Pane::Masked);
    }
    { Formula f; const int c = f.cube(); f.glow(f.add(G::Mul, { f.picture(f.coord(), { 255, 0, 0, 0 }), f.add(G::OneMinus, { c }, 3) }, 3)); CHECK(f.judge(mask).kind == Pane::Masked && open(mask, .125f, .5f) && !open(mask, .625f, .5f)); }  // dark where the city is bright
    { Formula f; const int c = f.cube(); f.glow(f.add(G::Mul, { c, f.add(G::OneMinus, { f.add(G::VertexColour, {}, 3) }, 3) }, 3)); CHECK(f.judge(mask).kind == Pane::Everywhere); }        // white corners hide it
    { Formula f; const int c = f.cube(), t = f.picture(f.coord(1, 1), { 0, 0, 0, 0, 0, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }); f.glow(f.add(G::Mul, { f.add(G::Mul, { t, t }, 3), c }, 3)); CHECK(f.judge(mask).kind == Pane::Everywhere); } // seen in one place of the second set only
    { // the coordinates stand still in steps: the pane in the third quarter must not be lost in a mean
        Formula f; const int c = f.cube(), four = f.add(G::Const, {}, 2, { 4, 4 }), step = f.add(G::Floor, { f.add(G::Mul, { f.add(G::Frac, { f.coord() }, 2), four }, 2) }, 2);
        const int t = f.picture(f.add(G::Div, { f.add(G::Add, { step, f.add(G::Const, {}, 2, { .5f, .5f }) }, 2), four }, 2), { 0, 0, 255, 0 });
        f.glow(f.add(G::Mul, { f.add(G::Sub, { t, f.add(G::Const, {}, 3, { .3f, .3f, .3f }) }, 3), c }, 3));
        const Pane p = f.judge(mask); CHECK(p.kind != Pane::Nothing && (p.kind == Pane::Everywhere || (open(mask, .625f, .5f) && !open(mask, .125f, .5f))));
    }
    { Formula f; const int c = f.cube(); f.glow(f.add(G::Mul, { f.picture(f.coord(), { 255, 0, 0, 0 }), c }, 3)); CHECK(f.judge(mask, 4).kind == Pane::Nothing && f.judge(mask, 400).kind == Pane::Masked); }   // stripes of one centimetre are no panes
    { // holes say nothing about the sharpness
        Formula f; f.own.out.flags = CutOut; const int c = f.cube(), t = f.picture(f.coord(), { 255, 0, 0, 0, 0, 0, 0, 0 }); f.glow(f.add(G::Mul, { f.add(G::Const, {}, 3, { 1, 1, 1 }), c }, 3));
        auto& hole = f.m.out[Materials::Built::Holes]; hole.in = f.all(t); hole.used = true; f.m.out[Materials::Built::SpecularPower].still = { 100, 100, 100 };
        CHECK(f.judge(mask, 4000).blur < .2f);
    }
    printf("ok\n");
}
