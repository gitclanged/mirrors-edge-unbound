// Which surfaces get rays, and where: made-up formulas go through the judgement of tools/city, and the mask is read as the card reads it.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../src/render/city_shader.h"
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
bool open(const std::vector<uint8_t>& mask, float u, float v, bool painted = false) {
    const int size = int(Pane::size) >> (painted ? 0 : Pane::cubeLod);
    const size_t start = Pane::bytes - (size * size * 4 - 1) / 3;
    const float x = u * size - .5f, y = v * size - .5f; const int i = int(floorf(x)), j = int(floorf(y));
    for (int k = 0; k < 4; ++k) if ((k & 1 ? x - i : 1 - x + i) * (k >> 1 ? y - j : 1 - y + j) >= 1 / 256.f && mask[start + size_t((j + (k >> 1) + size) % size) * size + (i + (k & 1) + size) % size]) return true;
    return false;
}
}

// Each connected pane must fill its box. A U or a rim has excess
// perimeter or a missing centre. Teeth can have almost the right area,
// so check the perimeter separately. AA can trim the four corner texels.
static int rectangles(std::vector<uint8_t> mask, int n = Pane::size) {
    if (mask.size() != n*n) return -1;
    int count = 0;
    for (auto& v : mask) v = v >= 128;
    std::vector<int> q;
    for (int cell = 0; cell < n*n; ++cell) if (mask[cell] == 1) {
        q.clear();
        mask[cell] = 2;
        q.push_back(cell);
        int l = n, t = n, r = 0, b = 0, edge = 0;
        for (size_t j = 0; j < q.size(); ++j) {
            int x = q[j]%n, y = q[j]/n;
            l = std::min(l,x); r = std::max(r,x);
            t = std::min(t,y); b = std::max(b,y);
            auto visit = [&](int a, int d) {
                if (a < 0 || a >= n || d < 0 || d >= n || !mask[d*n+a]) ++edge;
                else if (mask[d*n+a] == 1) {
                    mask[d*n+a] = 2;
                    q.push_back(d*n+a);
                }
            };
            visit(x-1,y); visit(x+1,y); visit(x,y-1); visit(x,y+1);
        }
        int w = r-l+1, h = b-t+1;
        if (std::min(w,h) < 2 || edge != 2*(w+h) || int(q.size()) < w*h-4 ||
            !mask[(t+h/2)*n+l+w/2]) return -1;
        ++count;
    }
    return count;
}

static void Shapes() {
    constexpr int n = Pane::size;
    std::vector<uint8_t> solid(n*n);
    for (int y = 20; y < 80; ++y) for (int x = 25; x < 50; ++x) solid[y*n+x] = 255;
    auto rim = solid, teeth = solid, notch = solid;
    for (int y = 22; y < 78; ++y) for (int x = 27; x < 48; ++x) rim[y*n+x] = 0;
    for (int y = 22; y < 78; y += 2) teeth[y*n+25] = 0;
    notch[34*n+25] = 0;
    CHECK(rectangles(solid) == 1 && rectangles(rim) < 0 && rectangles(teeth) < 0 && rectangles(notch) < 0);

    int total = 0;
    for (auto& m : windowMaps) {
        Picture p{m.width,m.height,std::vector<Pixel>(size_t(m.width)*m.height)};
        const int side = m.width > 1024 ? Pane::fine : int(Pane::size);
        auto mask = windowCoverage(m,p);
        CHECK(windowMap(m.material) == &m && !mask.empty());
        int panes = 0;
        for (auto& g : m.panes) {
            for (int i = 0; i < g.columns; ++i) for (int j = 0; j < g.rows; ++j) {
                const int x = int(((g.left+g.right)*.5f+i*g.dx)*side/m.width);
                const int y = int(((g.top+g.bottom)*.5f+j*g.dy)*side/m.height);
                CHECK(mask[y*side+x] >= 220);
                ++panes;
            }
        }
        if (panes == 0 || rectangles(mask,side) != panes) {
            printf("Broken panes in %s, expected %d got %d\n", m.material.data(), panes, rectangles(mask,side));
            exit(1);
        }
        // UV landmarks measured independently of the box list. On the
        // flats the V axis runs along a row, not up the wall.
        auto glass = [&](int u, int v) { return mask[(v*side/m.height)*side+u*side/m.width] >= 128; };
        if (m.material.ends_with("m_bdr01_01")) {
            CHECK(mask[(214*side/m.height)*side + 32*side/m.width] == 255); // mirrored join
            CHECK(glass(32,319) && glass(32,362) && glass(32,406));
            CHECK(!glass(1,319) && !glass(32,340) && !glass(32,383));
        }
        if (m.material.ends_with("m_bdr01_02")) {
            CHECK(glass(64,604) && glass(64,686) && !glass(64,643) && !glass(128,686));
        }
        if (m.material.ends_with("m_c_06_02"))
            CHECK(glass(250,12) && glass(250,170) && !glass(250,27) && !glass(128,170));
        if (m.width == 2048)
            CHECK(glass(1158,150) && !glass(1199,150) && !glass(1158,1400));
        total += panes;
    }
    // Compare the base texels and both halves of the overlapping
    // borders with the original across every seam, including wrap.
    Glazing panorama;
    const auto& vista = *windowMap("b_vista.sp01.m_vista_buildings_cubemap");
    const Picture mip{1024,1024,std::vector<Pixel>(1024*1024)};
    panorama.painted = windowCoverage(vista,mip);
    uint32_t layers = 0;
    std::vector<uint8_t> texels;
    const auto pane = paneOf(panorama,true,layers,texels);
    CHECK(layers == 64 && texels.size() == layers*Pane::bytes && (pane.flags & Pane::Fine));
    for (int k = 0; k < 64; ++k) for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        int i = (x + (k%8)*224 + Pane::fine-16)%Pane::fine;
        int j = (y + (k/8)*224 + Pane::fine-16)%Pane::fine;
        CHECK(texels[k*Pane::bytes + y*n+x] == panorama.painted[j*Pane::fine+i]);
    }
    printf("%zu window materials, %d whole panes\n",std::size(windowMaps),total);
}

static void Painted() {
    using W = WindowMap;
    CHECK(!windowMap("b_other.shop") && windowMap("b_vista.sp01.m_vista_buildings_cubemap"));
    CHECK(windowGlass("b_bd_skyscrapers.05") && windowGlass("p_sp01.sp01_slantedbuilding.test"));
    for (auto k : {"b_floor", "b_window_metal", "b_water", "b_lift", "b_frame", "unknown"}) CHECK(!windowGlass(k));
    CHECK(!windowMap("b_r_06.m_r_06_storefront_01_a")); // pane rectangles unused by these meshes
    CHECK(windowMap("b_c_06.m_c_06_02")->cube && !windowMap("b_c_06.m_c_06_02_reflection"));
    const Pixel white{255,255,255,255};
    {
        Picture narrowAtlas{128,128,std::vector<Pixel>(128*128,white)};
        Grid panes[] = {{4,0,16,128,8,16}};
        W tiny{"","",128,128,0,100,true,panes};
        auto mask = windowCoverage(tiny, narrowAtlas);
        CHECK(!open(mask,.01f,.5f,true) && open(mask,.08f,.5f,true));
        narrowAtlas.w = 64;
        CHECK(windowCoverage(tiny,narrowAtlas).empty());
    }
    { // A lower guard must only affect the material asking for it.
        Glazing rim;
        rim.w = rim.h = 1;
        rim.change = {2};
        std::vector<uint8_t> cells;
        uint32_t layers = 0;
        paneOf(rim, true, layers, cells);
        CHECK(!open(cells,.5f,.5f));
        rim.guard = 2;
        cells.clear();
        paneOf(rim, true, layers, cells);
        CHECK(open(cells,.5f,.5f));
    }
    Formula f;
    int uv = f.coord();
    int tex = f.picture(uv, std::vector<int>(512));
    auto& t = *f.g.nodes[tex].tex;
    Grid panes[] = {{128,96,320,224}};
    W map{"test", "specular", 512, 512, 0, 100, false, panes};
    t.path = map.texture;
    auto& picture = t.info.mips.front();
    auto bake = [&] { return paintMask(map, f.own, f.g); };
    picture.p[64*512+64] = white;
    auto dark = bake();
    for (int y = 96; y < 224; ++y) for (int x = 128; x < 320; ++x)
        picture.p[y*512+x] = picture.p[(y+256)*512+x] = white;
    Glazing g;
    g.painted = bake();
    CHECK(dark == g.painted); // painted light, dirt and shadow cannot change the outline
    CHECK(g.glass(3e4f, 200) && !g.glass(1e4f, 200));
    uint32_t layers = 0;
    std::vector<uint8_t> mask;
    const Pane p = paneOf(g, true, layers, mask);
    CHECK(p.kind == Pane::Masked && p.flags == (Pane::Painted | Pane::Window) && layers == 1 && mask.size() == Pane::bytes);
    CHECK(open(mask,.4f,.25f,true) && !open(mask,.4f,.75f,true) && !open(mask,.24f,.25f,true)); // sky and wall
    CHECK(mask.back() > 15 && mask.back() < 25); // mean coverage at the last mip
    f.own.out.flags = Unlit; CHECK(bake().empty());
    f.own.out.flags = ReadsCube; CHECK(bake().empty());
    map.cube = true;
    Glazing cube;
    cube.city = true;
    cube.painted = bake();
    CHECK(!cube.painted.empty());
    cube.w = cube.h = 1;
    cube.change = {128};
    layers = 0;
    mask.clear();
    const Pane two = paneOf(cube, true, layers, mask);
    CHECK(two.flags == (Pane::Window | Pane::Boost) && layers == 2 && mask.size() == 2*Pane::bytes);
    CHECK(mask[Pane::bytes-1] == 255 && mask.back() > 15 && mask.back() < 25);
    CHECK(mask[Pane::bytes + 100*256 + 100] && !mask[Pane::bytes + 100*256 + 10]);
    map.cube = false;
    f.own.out.flags = 0; f.own.channel = 1; CHECK(bake().empty());
    f.own.channel = 0; f.g.nodes[uv].c[0] = 2; CHECK(bake().empty());
    f.g.nodes[uv].c[0] = 1; t.info.w = 1024; CHECK(bake().empty());
    t.info.w = 512; t.path = "wall"; CHECK(bake().empty());
}

static void Optics() {
    using namespace ub::city;
    CHECK(WindowGain(0, 0) == 0 && WindowGain(1, 1) == .30f);
    CHECK(WindowGain(1, .7071f) > .33f && WindowGain(1, .7071f) < .35f);
    CHECK(WindowGain(1, 0) > .75f && WindowGain(1, 0) < .8f);
    CHECK(WindowGain(1, -.25f) == 2 * WindowGain(.5f, .25f));
    float peak = 0, last = 0, seam = 0;
    for (int i = -500; i <= 500; ++i) for (int j = -125; j <= 125; ++j) {
        float x = i*.03125f, y = j*.0625f;
        float a = PaneSlope(x,y), b = PaneSlope(y,x);
        CHECK(a == PaneSlope(x,y));
        peak = std::max(peak, 2560.f * sqrtf(a*a + b*b)); // focal length 1280, twice the tilt
        if (i % 32 == 0) {
            CHECK(fabsf(PaneSlope(x-.000025f,y)-PaneSlope(x+.000025f,y)) < 1e-6f);
            const float a0 = PaneSlope(x-.0001f,y), a1 = PaneSlope(x+.0001f,y);
            seam = std::max(seam, 2560.f * fabsf(a1-a0));
        }
    }
    CHECK(peak >= 4 && peak <= 6);
    CHECK(seam < .01f); // less than 1/100 pixel across 0.36 mm
    CHECK(Softness(13200,1,true) == 1 && Softness(6600,.3f,true) > .95f);
    CHECK(Softness(3200,.1f,true) == 0 && Softness(6600,1,true) < .1f);
    CHECK(RaySpacing(100,1,true,0) == 0 && RaySpacing(3000,1,false,0) == 0);
    CHECK(RaySpacing(400,.8f,true,0) == .5f && RaySpacing(400,-.8f,true,0) == .5f);
    CHECK(RaySpacing(400,.5f,true,0) == 0 && RaySpacing(400,.6f,true,0) < .5f);
    CHECK(RaySpacing(12000,1,true,.9f) == .9f);
    // Reconstruct constants and slopes at every position, including
    // just to either side of a join and during the density transition.
    for (int level = 0; level <= 100; ++level) {
        const float f = level * .01f;
        for (int q = -130; q <= 130; ++q) {
            const float u = q / 32.f;
            const int first = int(floorf(u*.5f))*2;
            float total = 0, slope = 0;
            for (int p = first; p <= first+2; ++p) {
                const float w = WindowTap(p-u,p,f);
                CHECK(w >= 0 && (f < 1 || !(p & 1) || w == 0));
                total += w;
                slope += w*p;
            }
            CHECK(fabsf(total-1) < 1e-6f && fabsf(slope-u) < 1e-6f);
        }
    }
    CHECK(RayWeight(0,1,.5f,true) == 1 && RayWeight(1,1,.5f,true) == 0);
    CHECK(RayWeight(0,1,.5f) == 0 && RayWeight(1,1,.5f) == 1);
    CHECK(FarBlend(.72f) == 0 && FarBlend(1) == 1);
    CHECK(rowBlur(4) == 0 && rowBlur(2.5f) == .5f && rowBlur(1) == 1);
    uint8_t stripes[64]{};
    for (int i = 0; i < 64; ++i) stripes[i] = i & 8 ? 254 : 0;
    filterRows(stripes,8,1,4);
    for (int i = 0; i < 64; ++i) CHECK(stripes[i] == (i & 8 ? 254 : 0));
    filterRows(stripes,8,8,1);
    for (uint8_t c : stripes) CHECK(c == 127);
    CHECK(Softness(6000,0) == 0 && Softness(12000,1) == .5f && Softness(12000,0) == 1);
    for (int cm = 0; cm <= 18000; ++cm) {
        const float s = Softness(float(cm),1);
        CHECK(s >= last && s-last < .0002f && s <= Softness(float(cm),.25f));
        int rays = 0;
        for (int k = 0; k < 4; ++k) {
            const float w = RayWeight(k&1,k>>1,s);
            CHECK(w <= RayWeight(k&1,k>>1,last));
            rays += w > 0;
        }
        CHECK(rays == (s < .5f ? 4 : s < 1 ? 2 : 1));
        last = s;
    }
    printf("peak angular shift at 1440p, centre of 90 degree view: %.3f pixels, seam %.5f\n", peak, seam);
}

int main() {
    Shapes();
    Painted();
    Optics();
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
