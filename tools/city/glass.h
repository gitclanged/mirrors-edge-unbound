// Which surfaces mirror the city, and where on them. Cube materials use their formula. For painted panes see painted.h.
// Glass is what is darker than its own reflection: there the picture of the city is what one sees. Paint, plastic sheets, scaffolding and railings only
// shine a little over their own colour. Brushed metal reflects as strongly as glass, but evenly and the same from every side, and it has a colour of its own.
#pragma once
#include "painted.h"

namespace city {
constexpr int paneStep = 5; // a change of the picture below 5 of 255 is not worth a ray

struct Glazing {
    const WindowMap* layout = nullptr;
    std::vector<uint8_t> painted; // actual pane area for reviewed windows, including those with weak cubes
    int guard = paneStep - 1; // cube scheduling threshold, before interpolation by the card
    bool city = false;   // reads a picture of a city, stands still, is lit and closed
    bool sure = true;    // false: also depends on something the mask cannot hold (a second set of coordinates, colours of the corners)
    bool even = false;   // paint, plastic, metal: the reflection is the same everywhere and from every side, or it follows the surface's own colour
    bool same = false;   // the first of the two
    float shine = 0;     // mean brightness of the reflection there with a white cube
    float times = 0;     // shine / body
    float share = 0;     // part of the texture that is panes: the reflection matters beside the surface's own light and shows clearly, and it is wide enough
    float body = 0;      // mean brightness of the surface there, without its reflection
    float strong = 0;    // greatest change of the picture between a dark and a bright reflection, 0..1 of the screen's range
    float power = 15;    // sharpness of the highlight there
    int w = 0, h = 0;
    std::vector<uint8_t> change; // the same for each texel, 0..255
    std::vector<uint8_t> pane;   // 1 = such a place, whatever its width
    float period[2]{1, 1};       // of the texture coordinates
    std::vector<Glazing> other;  // not sure: the same with other colours of the corners and other places on the second set of coordinates
    // flat: the largest flat piece that carries the material (cm2), cm: length of one unit of its texture coordinates there
    bool glass(float flat, float cm) {
        if (!painted.empty() && flat >= 2e4f) return true;
        bool any = rule(flat, cm);
        for (auto& o : other) any |= o.rule(flat, cm); // what may be glass gets its rays
        return any;
    }
    bool rule(float flat, float cm) {
        if (!city || pane.empty()) return false;
        // Wires, tubes, seams and scratches are no panes: a square of 25 cm around the place must be a pane for the most part (lit windows are full of small dark spots),
        // and all in all it must be 2 m2 in one plane (windows of cars, lamps and grilles are less), 0.7 m2 where windows are told from their wall with certainty.
        std::vector<float> a(pane.begin(), pane.end()), c(pane.size());
        for (int pass = 0; pass < 2; ++pass) {
            const int len = pass ? h : w, lines = pass ? w : h, r = int(std::min(12.5f / std::max(cm * period[pass] / len, 1e-3f), 8.f * len)); // over several repeats when they are small
            if (!r) continue;
            for (int l = 0; l < lines; ++l) {
                auto at = [&](int k) { k = (k % len + len) % len; return pass ? size_t(k) * w + l : size_t(l) * w + k; };
                double on = 0;
                for (int k = -r; k <= r; ++k) on += a[at(k)];
                for (int k = 0; k < len; ++k) { c[at(k)] = float(on / (2 * r + 1)); on += double(a[at(k + r + 1)]) - a[at(k - r)]; }
            }
            a.swap(c);
        }
        size_t wide = 0, all = 0;
        for (size_t i = 0; i < a.size(); ++i) { wide += a[i] > .7f; all += pane[i]; }
        share = wide * 8 >= all ? float(all) / float(a.size()) : 0; // the rim of a real pane goes too, so an eighth is enough
        if (share <= 0 || share * flat < (sure && body < .5f && !even ? 7e3f : 2e4f)) return false;
        if (shine < .07f) return false; // real glass throws back about a tenth at this angle; dark paint and tarpaulins less
        if (body > .5f && times < 1) return false; // brighter by itself than its reflection: wet concrete, tiles
        // Even surfaces: a black sheet that only shows its surroundings is a window. One with a colour of its own is a glass wall when it is large, else a sign or a door of metal.
        return !(even && (times < 2 || body > .06f && flat < 5e5f));
    }
};

inline float bright(const float* c) { return .2126f * c[0] + .7152f * c[1] + .0722f * c[2]; }
inline float shown(float light) { return powf(sat(light), 1 / 2.2f); }

// What a formula that reads a picture of a city says. own: what is known about the material already. corners: their colour, still: the place on every other
// set of coordinates (below 0: the mean of each picture there)
inline Glazing judge(Materials::Built m, const Baked& own, float corners = 1, float still = -1) {
    using G = Graph;
    using B = Materials::Built;
    Glazing s;
    auto& g = m.g;
    s.city = true;
    s.period[0] = 1 / own.out.uv[0];
    s.period[1] = 1 / own.out.uv[1];
    const float du = 1 / own.out.uv[0], dv = 1 / own.out.uv[1];
    std::vector<Values> val;
    std::array<std::vector<float>, 4> vertex;
    for (auto& c : vertex) c.assign(Materials::block, corners);
    auto run = [&](const float* u, const float* v, int n, float step) { Materials::run(g, own.channel, u, v, n, val, step, &vertex, still < 0 ? .5f : still); };
    bool coloured = false, second = false;
    for (auto& n : g.nodes) coloured |= n.op == G::VertexColour, second |= n.op == G::Coord && n.channel != own.channel;
    s.sure = !coloured && !second;
    { // how fast does each texture run along the coordinates (chooses the mip level), and does it really come back after one period?
        constexpr int places = 16;
        constexpr float near_ = 1 / 4096.f;
        float u[5 * places], v[5 * places];
        for (int k = 0; k < 5 * places; ++k) {
            const int p = k % places, way = k / places; // itself, a little beside it, one period on
            u[k] = (fmodf(.013f + .618034f * p, 1.f) + (way == 1 ? near_ : way == 3 ? 1 : 0)) * du;
            v[k] = (fmodf(.017f + .754878f * p, 1.f) + (way == 2 ? near_ : way == 4 ? 1 : 0)) * dv;
        }
        run(u, v, 5 * places, 0);
        for (auto& n : g.nodes) {
            if (n.op != G::Sample) continue;
            auto& q = n.in[0];
            const std::vector<float>* c[2] = {&val[q.node].c[q.pick[0]], &val[q.node].c[q.picks > 1 ? q.pick[1] : q.pick[0]]};
            float rate[2]{};
            bool moves = false;
            for (int a = 0; a < 2; ++a) {
                auto& x = *c[a];
                for (int way = 1; way < 5; ++way) {
                    float d[places];
                    for (int p = 0; p < places; ++p) {
                        d[p] = x[way * places + p] - x[p];
                        moves |= fabsf(x[p] - x[0]) > 1e-4f;
                        if (way > 2) s.sure &= fabsf(d[p] - roundf(d[p])) < 2e-4f && (d[p] == 0 || !(a ? n.tex->info.clampY : n.tex->info.clampX));
                        else d[p] = fabsf(d[p]) / (near_ * (way == 1 ? du : dv)) * 1.001f; // a tie between two sizes goes to the smaller one, whatever the last digit
                    }
                    if (way > 2) continue;
                    std::nth_element(d, d + places / 2, d + places); // as most of it runs: not a jump back to 0, nor a step in what another picture adds
                    rate[a] = std::max(rate[a], d[places / 2]);
                }
            }
            n.du = moves ? std::max(rate[0], 1e-4f) : still < 0 ? 0 : 1e-4f; // stands still in steps: the card takes the finest size
            n.dv = moves ? std::max(rate[1], 1e-4f) : still < 0 ? 0 : 1e-4f;
        }
    }
    auto cubeIs = [&](float x) { for (int c : g.cityCubes) for (int k = 0; k < 3; ++k) g.nodes[c].c[k] = x; };
    auto angleIs = [&](float cosine, int side = 0) { // side: from the right, from above, from the left, from below
        const float sine = sqrtf(1 - cosine * cosine), x = side & 1 ? 0 : side ? -sine : sine, y = side & 1 ? side == 1 ? sine : -sine : 0;
        for (auto& r : g.rims) g.nodes[r.node].c[0] = r.base + (1 - r.base) * powf(1 - cosine, r.power);
        for (int e : g.eyes) { auto& n = g.nodes[e >= 0 ? e : -e - 1]; n.c[0] = e >= 0 ? x : -x; n.c[1] = e >= 0 ? y : -y; n.c[2] = cosine; }
    };
    s.w = std::max(own.fineW, int(Pane::size)); // keep the original 256 sample minimum even on a small source
    s.h = std::max(own.fineH, int(Pane::size));
    const size_t n = size_t(s.w) * s.h;
    const float step = sqrtf(du * dv / float(n));
    const bool holes = own.out.flags & CutOut;
    s.change.assign(n, 0);
    std::vector<uint8_t> pane(n), closed(n);
    std::vector<float> straight(n), shone(n), body(n), spec(n);
    std::vector<float> pu(Materials::block), pv(Materials::block);
    double sum[3]{}, square[3]{}, flatSum = 0;
    size_t solid = 0;
    const bool turns = !g.rims.empty() || !g.eyes.empty(); // does it depend on the angle of view at all?
    float dark[Materials::block][6], full[Materials::block][6], change[Materials::block];
    uint8_t open[Materials::block];
    // the formula at these places with a black and a white cube, and how much the picture changes between them
    auto answer = [&](int count, float step) {
        for (int white = 0; white < 2; ++white) {
            cubeIs(float(white));
            run(pu.data(), pv.data(), count, step);
            for (int k = 0; k < count; ++k) {
                float* to = white ? full[k] : dark[k];
                for (int q = 0; q < 3; ++q) { to[q] = Materials::lit(m, val, q, k); to[3 + q] = Materials::good(m.take(val, B::Glow, q, k)); }
                if (!white) open[k] = holes && m.take(val, B::Holes, 0, k) < m.clip;
            }
        }
        for (int k = 0; k < count; ++k) {
            change[k] = 0;
            for (int q = 0; q < 3; ++q) for (float light : {.3f, 1.f, 2.5f, 5.f}) // shade to full sun; exposure .6 lies between the .46 of Edge and the .9 of the flight
                change[k] = std::max(change[k], fabsf(shown((full[k][q] * light + full[k][3 + q]) * .6f) - shown((dark[k][q] * light + dark[k][3 + q]) * .6f)));
        }
    };
    if (s.sure) { // is it the same again on other repeats? Otherwise one mask cannot hold it
        float first[Materials::block];
        angleIs(.5f);
        for (int way = 0; way < 5; ++way) {
            for (int k = 0; k < Materials::block; ++k) { pu[k] = (fmodf(.618034f * k, 1.f) + (way == 1 ? 1 : way == 2 ? 23 : 0)) * du; pv[k] = (fmodf(.754878f * k, 1.f) + (way == 3 ? 1 : way == 4 ? -29 : 0)) * dv; }
            answer(Materials::block, step);
            int others = 0;
            for (int k = 0; k < Materials::block; ++k) if (!way) first[k] = change[k]; else others += fabsf(first[k] - change[k]) * 255 >= paneStep - 1;
            s.sure &= others * 100 <= Materials::block; // at a hard edge a place may fall to either side
        }
    }
    const int sides = g.eyes.empty() ? 1 : 4;
    for (int e = turns ? 0 : 1; e < (turns ? 3 : 2); ++e) for (int side = 0; side < (e ? sides : 1); ++side) {
        angleIs(e == 0 ? 1.f : e == 1 ? .5f : .1f, side);
        for (size_t at = 0; at < n; at += Materials::block) {
            const int count = int(std::min<size_t>(Materials::block, n - at));
            for (int k = 0; k < count; ++k) { size_t i = at + k; pu[k] = (float(i % s.w) + .5f) / s.w * du; pv[k] = (float(i / s.w) + .5f) / s.h * dv; }
            answer(count, step);
            for (int k = 0; k < count; ++k) {
                const size_t i = at + k;
                s.change[i] = std::max(s.change[i], uint8_t(sat(change[k]) * 255 + .5f)); // also in holes: from near their rim lies elsewhere
                if (open[k]) continue;
                float add[3], least[3]; // what the reflection changes, and what is there without it
                for (int q = 0; q < 3; ++q) { const float a = dark[k][q] + dark[k][3 + q], b = full[k][q] + full[k][3 + q]; add[q] = fabsf(b - a); least[q] = std::min(a, b); }
                s.strong = std::max(s.strong, change[k]);
                closed[i] = 1;
                const float shine = bright(add), bare = bright(least);
                const bool seen = shine >= .6f * bare && shown((bare + shine * .9f) * 1.2f) - shown((bare + shine * .05f) * 1.2f) >= .07f; // half in the sun
                if (e == 1 && (!side || seen && !pane[i])) pane[i] = seen, shone[i] = shine, body[i] = bare;
                if (side) continue;
                if (e == 0) straight[i] = shine;
                if (e == 2) flatSum += shine;
                if (e != 1) continue;
                ++solid;
                spec[i] = std::max(m.take(val, B::SpecularPower, 0, k), 0.f);
                sum[0] += shine; square[0] += double(shine) * shine;
                sum[1] += body[i]; square[1] += double(body[i]) * body[i];
                const float times = shine / (body[i] + .002f);
                sum[2] += times; square[2] += double(times) * times;
            }
        }
    }
    if (!solid) return s;
    double front = 0;
    for (float f : straight) front += f;
    auto spread = [&](int k) { double a = sum[k] / solid; return a > 1e-9 ? sqrt(std::max(square[k] / solid - a * a, 0.)) / a : 0.; };
    s.same = (!turns || flatSum < front * 1.3) && (spread(0) < .01 || spread(0) < .1 && spread(1) < .1);
    s.even = s.same || (sum[2] / solid > 0 && spread(2) < .15);
    {
        double all = 0, sumBody = 0, sumShine = 0;
        for (size_t i = 0; i < n; ++i) if (pane[i]) { ++all; sumBody += body[i]; sumShine += shone[i]; }
        s.body = all ? float(sumBody / all) : 0;
        s.shine = all ? float(sumShine / all) : 0;
        s.times = s.shine / std::max(s.body, 1e-3f);
        s.pane = std::move(pane);
    }
    std::vector<std::pair<float, float>> by; // sharpness, weighted by how much is seen there
    double all = 0, up = 0;
    for (size_t i = 0; i < n; ++i) if (s.change[i] > 8 && closed[i]) { by.push_back({spec[i], float(s.change[i])}); all += s.change[i]; }
    std::sort(by.begin(), by.end());
    for (auto& [p, f] : by) if ((up += f) * 2 >= all) { s.power = p; break; }
    if (still < 0 && corners == 1 && (coloured || second)) // seen white and on the mean of the second set so far
        for (float c : {1.f, .5f, 0.f}) for (float at : {-1.f, .13f, .37f, .61f, .87f}) if ((coloured || c == 1) && (second || at < 0) && !(c == 1 && at < 0)) s.other.push_back(judge(m, own, c, at));
    return s;
}
inline Glazing survey(Materials& ms, size_t number) {
    auto& own = ms[number];
    const auto* paint = windowMap(own.name);
    if ((!paint && !(own.out.flags & ReadsCube)) || own.out.flags & (SeeThrough | Sky | Unlit)) return {};
    Baked b;
    b.name = own.name;
    b.from = own.from;
    Materials::Built m;
    try {
        if (!ms.read(b, m) || m.g.waves) return {};
        if (!m.g.cityCubes.empty()) {
            auto s = judge(m, own);
            s.layout = paint;
            if (paint && paint->cube) s.painted = paintMask(*paint, own, m.g);
            // Stormdrain: 2 or 3 levels at the probes can mean 5 to 7
            // between them. The material still masks the ray.
            if (own.name == "b_r_05.m_r_05_storefront_01" || own.name == "b_r_06.m_r_06_facade_01")
                s.guard = 2;
            return s;
        }
        Glazing s;
        s.layout = paint;
        if (paint && !paint->cube) s.painted = paintMask(*paint, own, m.g);
        return s;
    } catch (const std::exception&) { return {}; }
}

// At a flat angle the sampler already selects a smaller mip. As a
// pane shrinks below four pixels, mix in the local mean on that axis.
// Bake it here to avoid extra samples during play. Don't feed these
// values back into the pyramid or the blur would accumulate.
inline float rowBlur(float pixels) {
    const float t = sat((4 - pixels)/3);
    return t*t*(3-2*t);
}
inline void filterRows(uint8_t* cells, int n, float width, float height) {
    std::vector<uint8_t> copy;
    auto pass = [&](float span, int step) {
        if (span >= 4) return;
        const float k = .25f * rowBlur(span);
        copy.assign(cells,cells+n*n);
        for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
            int i = y*n+x, at = step == 1 ? x : y;
            int a = i - step + (at == 0 ? n*step : 0);
            int b = i + step - (at == n-1 ? n*step : 0);
            cells[i] = uint8_t(copy[i] + k*(copy[a]+copy[b]-2*copy[i]) + .5f);
        }
    };
    pass(width,1);
    pass(height,n);
}

// The greatest value of all texels a cell touches: no pane gets lost, however thin. The reader takes the four cells around its place (linear filter, anything above 0), that covers what lies just beside.
inline Pane paneOf(const Glazing& s, bool glass, uint32_t& layers, std::vector<uint8_t>& texels) {
    Pane p{};
    p.strength = s.strong;
    p.blur = s.power > 0 ? acosf(powf(.5f, 1 / std::max(s.power, 1.f))) : 1.57f;
    if (!glass) return p;
    size_t on = 0;
    for (uint8_t v : s.change) on += v >= paneStep;
    if (s.painted.empty() && (!s.sure || on * 100 > s.change.size() * 97)) { p.kind = Pane::Everywhere; return p; } // hardly anything to save
    constexpr int size = Pane::size;
    std::vector<uint8_t> level(size_t(size) * size);
    const bool paintOnly = !s.painted.empty() && !s.city;
    if (!s.painted.empty()) p.flags = Pane::Window | (paintOnly ? Pane::Painted : Pane::Boost);
    const bool fine = s.painted.size() == size_t(Pane::fine)*Pane::fine;
    if (fine) p.flags |= Pane::Fine;
    if (!paintOnly && (!s.sure || s.change.empty())) std::fill(level.begin(), level.end(), uint8_t(255));
    else if (!paintOnly) for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const int x0 = x * s.w / size, x1 = ((x + 1) * s.w + size - 1) / size, y0 = y * s.h / size, y1 = ((y + 1) * s.h + size - 1) / size;
            bool any = false;
            for (int b = y0; b < y1 && !any; ++b) for (int a = x0; a < x1; ++a) if (s.change[size_t(b) * s.w + a] >= s.guard) { any = true; break; }
            level[size_t(y) * size + x] = any ? 255 : 0;
        }
    p.kind = Pane::Masked;
    p.layer = layers;
    // Reviewed cubes keep their original conservative scheduling mask. The
    // extra layer holds area, so diffuse light changes only inside the glass.
    const int tiles = fine ? Pane::tiles : 1;
    const int count = s.painted.empty() ? 0 : tiles*tiles;
    // Typical cell under a random point of glass. Small auxiliary
    // slots should not soften a whole shop front.
    float width = 0, height = 0, total = 0;
    if (s.layout && count) for (auto& g : s.layout->panes) {
        float x = float(g.right-g.left)/s.layout->width, y = float(g.bottom-g.top)/s.layout->height;
        float area = x*y*g.rows*g.columns;
        width += x*area;
        height += y*area;
        total += area;
    }
    for (int k = paintOnly ? 0 : -1; k < count; ++k) {
        ++layers;
        const bool area = k >= 0;
        if (area && !fine) level = s.painted;
        if (area && fine) {
            level.resize(size*size);
            const int left = k%tiles*Pane::inner + Pane::fine - Pane::border;
            const int top = k/tiles*Pane::inner + Pane::fine - Pane::border;
            for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x)
                level[y*size+x] = s.painted[((top+y)%Pane::fine)*Pane::fine + (left+x)%Pane::fine];
        }
        for (int n = size; n; n /= 2) {
            texels.insert(texels.end(), level.begin(), level.end());
            if (area && total > 0 && n < size && n > 1 && (!fine || n >= 32)) {
                float scale = n * (fine ? float(Pane::fine)/size : 1.f) / total;
                filterRows(texels.data()+texels.size()-n*n, n, width*scale, height*scale);
            }
            std::vector<uint8_t> next(size_t(n / 2) * (n / 2));
            for (int y = 0; y < n / 2; ++y) for (int x = 0; x < n / 2; ++x) {
                auto a = &level[size_t(2*y)*n + 2*x];
                next[size_t(y)*(n/2)+x] = area ? uint8_t((a[0]+a[1]+a[n]+a[n+1]+2)/4)
                                                : std::max({a[0],a[1],a[n],a[n+1]});
            }
            level.swap(next);
        }
    }
    return p;
}
} // namespace city
