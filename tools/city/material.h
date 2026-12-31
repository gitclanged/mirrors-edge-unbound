// A material's formula, read from the installed maps, worked out over one repeat of its texture: the flat colour and the glow.
// What depends on the viewer gets one still value: a cube is the mean of its horizon, a Fresnel term is seen at 45 degrees, time stands still.
#pragma once
#include "bc1.h"
#include "format.h"
#include <deque>
#include <set>

namespace city {
struct Object {
    const Package* pkg = nullptr;
    int id = 0;
    explicit operator bool() const { return pkg && id > 0; }
    bool operator<(const Object& b) const { return std::pair{pkg, id} < std::pair{b.pkg, b.id}; }
    std::string path() const { return pkg->path(id); }
};

struct Loaded2D { // a texture with its mips, linear values
    std::string path;
    TextureInfo info;
    std::array<float, 256> curve[4];
};

struct TextureStore {
    Library& lib;
    std::mutex lock;
    struct Kept { std::shared_ptr<Loaded2D> tex; size_t bytes, used; };
    std::map<std::string, Kept> textures;
    size_t held = 0, clock = 0;
    size_t budget = 512u << 20; // what is not in use any more makes room beyond this
    std::map<std::string, V> cubes;
    int limit = 512;
    explicit TextureStore(Library& l) : lib(l) {}
    std::shared_ptr<Loaded2D> get(Object o) {
        auto key = o.path();
        {
            std::lock_guard g(lock);
            auto f = textures.find(key);
            if (f != textures.end()) { f->second.used = ++clock; return f->second.tex; }
        }
        auto t = std::make_shared<Loaded2D>();
        t->path = key;
        t->info = readTexture(lib, *o.pkg, o.id, 2 * limit, true);
        for (int c = 0; c < 4; ++c)
            for (int i = 0; i < 256; ++i) {
                float v = i / 255.f;
                if (t->info.srgb && c < 3) v = toLinear(v);
                t->curve[c][i] = t->info.unpackMin[c] + v * (t->info.unpackMax[c] - t->info.unpackMin[c]);
            }
        size_t bytes = 0;
        for (auto& m : t->info.mips) bytes += m.p.size() * sizeof(Pixel);
        std::lock_guard g(lock);
        auto [f, fresh] = textures.try_emplace(key, Kept{t, bytes, ++clock});
        auto out = f->second.tex;
        if (fresh) held += bytes;
        while (held > budget) {
            auto old = textures.end();
            for (auto i = textures.begin(); i != textures.end(); ++i) if (i->second.tex.use_count() == 1 && (old == textures.end() || i->second.used < old->second.used)) old = i;
            if (old == textures.end()) break;
            held -= old->second.bytes;
            textures.erase(old);
        }
        return out;
    }
    // mean colour of a cube around the horizon
    V cube(Object o) {
        auto key = o.path();
        {
            std::lock_guard g(lock);
            auto f = cubes.find(key);
            if (f != cubes.end()) return f->second;
        }
        V sum{};
        float weight = 0;
        const char* faces[6] = {"FacePosX", "FaceNegX", "FacePosY", "FaceNegY", "FacePosZ", "FaceNegZ"};
        o.pkg->properties(o.id, [&](const auto& k, Reader v) {
            for (int f = 0; f < 6; ++f) {
                if (k != faces[f]) continue;
                auto [p, id] = lib.resolve(*o.pkg, v.i());
                if (!p || !id) return;
                auto t = readTexture(lib, *p, id, 64, false);
                if (t.mips.empty()) return;
                auto& m = t.mips[0];
                for (int y = 0; y < m.h; ++y)
                    for (int x = 0; x < m.w; ++x) {
                        float a = 2 * (x + .5f) / m.w - 1, b = 1 - 2 * (y + .5f) / m.h; // Unreal: z is up inside the faces 4 and 5
                        V d = f == 0 ? V{1, b, -a} : f == 1 ? V{-1, b, a} : f == 2 ? V{a, 1, -b} : f == 3 ? V{a, -1, b} : f == 4 ? V{a, b, 1} : V{-a, b, -1};
                        float w = 1 / powf(dot(d, d), 1.5f);
                        d = unit(d);
                        if (fabsf(d.y) > .35f) continue; // the cube is stored with y up
                        auto q = m.p[size_t(y) * m.w + x];
                        sum = sum + V{toLinear(q.r / 255.f), toLinear(q.g / 255.f), toLinear(q.b / 255.f)} * w;
                        weight += w;
                    }
            }
        });
        V mean = weight > 0 ? sum * (1 / weight) : V{.4f, .45f, .5f};
        std::lock_guard g(lock);
        return cubes[key] = mean;
    }
};

struct Graph {
    enum Op { Const, Coord, Sample, Add, Sub, Mul, Div, Lerp, Pow, Clamp, OneMinus, Abs, Floor, Ceil, Frac, Sqrt, Sin, Cos, Dot, Cross, Append, Mask, Desat, If, Norm, VertexColour };
    struct In { int node = -1; uint8_t pick[4]{}; int picks = 0; };
    struct Node {
        Op op = Const;
        In in[5];
        float c[4]{};
        int n = 1; // components of the result
        int channel = 0;
        std::shared_ptr<Loaded2D> tex;
        float du = 0, dv = 0; // texture repeats per unit of the chosen coordinates
    };
    std::vector<Node> nodes;
    std::map<int, int> done;
    uint32_t flags = 0;
    std::set<std::string> notes;
    std::vector<int> cubes; // nodes that hold the value of the chapter's cube
    std::vector<int> cityCubes, eyes; // nodes that hold any picture of a city; the direction of view (n) or of the mirrored view (-n - 1)
    bool waves = false;               // moves with time: a flat mirror would be wrong
    struct Rim { int node; float power, base; };
    std::vector<Rim> rims; // nodes that depend on the angle of view
};

struct Baked {
    std::string name;
    Object from;
    Material out{};
    int channel = 0;
    Mirror mirror{none, {}, 1, 1, 1, 0, {}, 0};
    std::vector<uint8_t> colour, glow, shine;
    int w = 0, h = 0, mips = 0, glowMips = 0, shineW = 0, shineH = 0, shineMips = 0;
    int fineW = 4, fineH = 4; // size at which one repeat of the formula shows all its textures
    std::vector<std::string> notes;
};

struct Values { std::array<std::vector<float>, 4> c; };

struct Materials {
    Library& lib;
    TextureStore store;
    std::deque<Baked> all;
    std::map<std::string, uint32_t> byName;
    Object chapterCube; // stands in for the generic outdoor cube
    std::string print;  // names to explain
    explicit Materials(Library& l) : lib(l), store(l) {}
    size_t size() const { return all.size(); }
    Baked& operator[](size_t i) { return all[i]; }
    uint32_t number(const Package& pkg, int id) {
        auto n = id ? pkg.path(id) : std::string("none");
        auto [f, fresh] = byName.try_emplace(n, uint32_t(all.size()));
        if (fresh) {
            Baked b;
            b.name = n;
            b.from = {&pkg, id};
            all.push_back(std::move(b));
        }
        return f->second;
    }

    using Props = std::map<std::string, Reader>;
    static Props properties(Object o) {
        Props p;
        o.pkg->properties(o.id, [&](const auto& k, Reader v) { p.emplace(k, v); });
        return p;
    }
    // tagged fields of a struct inside a property
    static Props fields(const Package& p, Reader& r) {
        Props out;
        for (;;) {
            auto key = p.name(r);
            if (key == "None") return out;
            auto kind = p.name(r);
            int n = r.count(1 << 26);
            r.take(4);
            if (kind == "StructProperty") r.take(8);
            if (kind == "BoolProperty" && !n) n = 4;
            out.emplace(key, Reader{r.take(n)});
        }
    }
    struct Settings { // what material instances change
        std::map<std::string, float> scalar;
        std::map<std::string, std::array<float, 4>> vector;
        std::map<std::string, Object> texture;
        std::map<std::string, bool> flip;
    };
    Object parentOf(Object o, Settings& s, std::vector<std::string>& notes) {
        for (int depth = 0; o && depth < 12; ++depth) {
            auto kind = o.pkg->type(o.id);
            if (kind == "Material" || kind == "DecalMaterial") return o;
            auto p = properties(o);
            auto each = [&](const char* list, auto f) {
                auto i = p.find(list);
                if (i == p.end()) return;
                Reader r = i->second;
                for (int n = r.count(256); n--;) {
                    auto e = fields(*o.pkg, r);
                    auto name = e.find("ParameterName"), value = e.find("ParameterValue");
                    if (name == e.end()) continue;
                    f(o.pkg->name(name->second), value == e.end() ? nullptr : &value->second);
                }
            };
            each("ScalarParameterValues", [&](const std::string& n, Reader* v) { s.scalar.try_emplace(n, v ? v->get<float>() : 0.f); });
            each("VectorParameterValues", [&](const std::string& n, Reader* v) { s.vector.try_emplace(n, v ? v->get<std::array<float, 4>>() : std::array<float, 4>{}); });
            each("TextureParameterValues", [&](const std::string& n, Reader* v) { if (v) { auto [q, id] = lib.resolve(*o.pkg, v->i()); if (q && id) s.texture.try_emplace(n, Object{q, id}); } });
            switches(o, s);
            auto up = p.find("Parent");
            if (up == p.end()) { notes.push_back("instance without parent"); return {}; }
            auto [q, id] = lib.resolve(*o.pkg, up->second.i());
            o = {q, id};
        }
        return {};
    }
    // Static switches of an instance lie behind the compiled shaders in its native data: the list is found by its shape
    // (name, value, override, 16 byte id), checked entry by entry.
    static void switches(Object o, Settings& s) {
        Reader r = o.pkg->properties(o.id, [](const auto&, Reader) {});
        auto b = r.bytes;
        auto word = [&](size_t at) { int v; memcpy(&v, b.data() + at, 4); return v; };
        for (size_t at = 0; at + 4 + 32 <= b.size(); ++at) {
            int n = word(at);
            if (n < 1 || n > 64 || at + 4 + 32 * size_t(n) > b.size()) continue;
            bool ok = true;
            for (int i = 0; ok && i < n; ++i) {
                size_t e = at + 4 + 32 * i;
                int name = word(e);
                ok = name > 0 && name < int(o.pkg->names.size()) && word(e + 4) >= 0 && word(e + 4) < 100 && (word(e + 8) | 1) == 1 && (word(e + 12) | 1) == 1 && o.pkg->names[name] != "None" && (word(e + 16) || word(e + 20));
            }
            if (!ok) continue;
            for (int i = 0; i < n; ++i) {
                size_t e = at + 4 + 32 * i;
                Reader q{b.subspan(e, 8)};
                if (word(e + 12)) s.flip.try_emplace(o.pkg->name(q), word(e + 8) != 0);
            }
            return;
        }
    }

    struct Builder {
        Materials& m;
        Object mat;
        Settings& set;
        Graph& g;
        int depth = 0;
        int constant(std::array<float, 4> v, int n) {
            Graph::Node d;
            memcpy(d.c, v.data(), 16);
            d.n = n;
            g.nodes.push_back(d);
            return int(g.nodes.size()) - 1;
        }
        Graph::In pass(int node) {
            Graph::In i;
            i.node = node;
            i.picks = g.nodes[node].n;
            for (int k = 0; k < 4; ++k) i.pick[k] = uint8_t(k);
            return i;
        }
        // an input struct: the expression it leads to and the channels it takes
        Graph::In input(const Props& p, const char* name) {
            auto f = p.find(name);
            if (f == p.end()) return {};
            Reader r = f->second;
            return input(fields(*mat.pkg, r));
        }
        Graph::In input(const Props& e) {
            auto x = e.find("Expression");
            if (x == e.end()) return {};
            int id = Reader(x->second).i();
            if (id <= 0) return {};
            Graph::In i;
            i.node = expression(id);
            auto on = [&](const char* k) { auto q = e.find(k); return q != e.end() && Reader(q->second).i() != 0; };
            if (on("Mask")) {
                const char* k[4] = {"MaskR", "MaskG", "MaskB", "MaskA"};
                for (int c = 0; c < 4; ++c) if (on(k[c])) i.pick[i.picks++] = uint8_t(c);
            }
            int have = g.nodes[i.node].n;
            if (!i.picks) i = pass(i.node);
            for (int c = 0; c < i.picks; ++c) if (i.pick[c] >= have) i.pick[c] = have == 1 ? 0 : i.pick[c]; // reading a missing channel gives 0 or the fourth of a texture
            return i;
        }
        Graph::In number(float v) { return pass(constant({v, v, v, v}, 1)); }
        int make(Graph::Op op, std::initializer_list<Graph::In> in, int n) {
            Graph::Node d;
            d.op = op;
            int k = 0;
            for (auto& i : in) d.in[k++] = i.node < 0 ? number(0) : i;
            d.n = n;
            g.nodes.push_back(d);
            return int(g.nodes.size()) - 1;
        }
        int expression(int id) {
            if (auto f = g.done.find(id); f != g.done.end()) return f->second;
            check(++depth < 200);
            int n = build(id);
            --depth;
            return g.done[id] = n;
        }
        int build(int id) {
            const Package& pkg = *mat.pkg;
            auto kind = pkg.type(id);
            if (kind.starts_with("MaterialExpression")) kind = kind.substr(18);
            auto p = properties({&pkg, id});
            auto real = [&](const char* k, float d) { auto f = p.find(k); return f == p.end() ? d : Reader(f->second).get<float>(); };
            auto on = [&](const char* k) { auto f = p.find(k); return f != p.end() && Reader(f->second).i() != 0; };
            auto name = [&] { auto f = p.find("ParameterName"); if (f == p.end()) return std::string(); Reader r = f->second; return pkg.name(r); };
            auto wide = [&](const Graph::In& a, const Graph::In& b) { return a.picks <= 1 ? std::max(b.picks, 1) : b.picks <= 1 ? a.picks : std::min(a.picks, b.picks); };
            auto two = [&](Graph::Op op, const char* x = "A", const char* y = "B") { auto a = input(p, x), b = input(p, y); return make(op, {a, b}, wide(a, b)); };
            auto one = [&](Graph::Op op, const char* x = "Input") { auto a = input(p, x); return make(op, {a}, std::max(a.picks, 1)); };

            if (kind == "Constant") return constant({real("R", 0)}, 1);
            if (kind == "Constant2Vector") return constant({real("R", 0), real("G", 0)}, 2);
            if (kind == "Constant3Vector") return constant({real("R", 0), real("G", 0), real("B", 0)}, 3);
            if (kind == "Constant4Vector") return constant({real("R", 0), real("G", 0), real("B", 0), real("A", 0)}, 4);
            if (kind == "ScalarParameter") { auto f = set.scalar.find(name()); return constant({f == set.scalar.end() ? real("DefaultValue", 0) : f->second}, 1); }
            if (kind == "VectorParameter") {
                auto f = set.vector.find(name());
                std::array<float, 4> v{};
                if (f != set.vector.end()) v = f->second;
                else if (auto d = p.find("DefaultValue"); d != p.end()) v = Reader(d->second).get<std::array<float, 4>>();
                return constant(v, 4);
            }
            if (kind == "Add") return two(Graph::Add);
            if (kind == "Subtract") return two(Graph::Sub);
            if (kind == "Multiply") return two(Graph::Mul);
            if (kind == "Divide") return two(Graph::Div);
            if (kind == "Power") return two(Graph::Pow, "Base", "Exponent");
            if (kind == "LinearInterpolate") { auto a = input(p, "A"), b = input(p, "B"), c = input(p, "Alpha"); return make(Graph::Lerp, {a, b, c}, wide(a, b)); }
            if (kind == "Clamp") { auto a = input(p, "Input"), b = input(p, "Min"), c = input(p, "Max"); if (b.node < 0) b = number(0); if (c.node < 0) c = number(1); return make(Graph::Clamp, {a, b, c}, std::max(a.picks, 1)); }
            if (kind == "ConstantClamp") { auto a = input(p, "Input"); return make(Graph::Clamp, {a, number(real("Min", 0)), number(real("Max", 1))}, std::max(a.picks, 1)); }
            if (kind == "OneMinus") return one(Graph::OneMinus);
            if (kind == "Abs") return one(Graph::Abs);
            if (kind == "Floor") return one(Graph::Floor);
            if (kind == "Ceil") return one(Graph::Ceil);
            if (kind == "Frac") return one(Graph::Frac);
            if (kind == "SquareRoot") return one(Graph::Sqrt);
            if (kind == "Normalize") return one(Graph::Norm, "VectorInput");
            if (kind == "Sine" || kind == "Cosine") { auto a = input(p, "Input"); int q = make(Graph::Mul, {a, number(6.2831853f / std::max(real("Period", 1), 1e-6f))}, std::max(a.picks, 1)); return make(kind == "Sine" ? Graph::Sin : Graph::Cos, {pass(q)}, g.nodes[q].n); }
            if (kind == "DotProduct") { auto a = input(p, "A"), b = input(p, "B"); int q = make(Graph::Dot, {a, b}, 1); g.nodes[q].channel = wide(a, b); return q; }
            if (kind == "CrossProduct") return make(Graph::Cross, {input(p, "A"), input(p, "B")}, 3);
            if (kind == "AppendVector") { auto a = input(p, "A"), b = input(p, "B"); return make(Graph::Append, {a, b}, std::clamp(a.picks + b.picks, 1, 4)); }
            if (kind == "Desaturation") {
                auto a = input(p, "Input"), b = input(p, "Percent");
                if (b.node < 0) b = number(1);
                int q = make(Graph::Desat, {a, b}, 3);
                std::array<float, 4> l{.3f, .59f, .11f, 0};
                if (auto f = p.find("LuminanceFactors"); f != p.end()) l = Reader(f->second).get<std::array<float, 4>>();
                memcpy(g.nodes[q].c, l.data(), 16);
                return q;
            }
            if (kind == "If") {
                auto a = input(p, "A"), b = input(p, "B"), x = input(p, "AGreaterThanB"), y = input(p, "AEqualsB"), z = input(p, "ALessThanB");
                return make(Graph::If, {a, b, x, y, z}, std::max({x.picks, y.picks, z.picks, 1}));
            }
            if (kind == "ComponentMask" || kind == "StaticComponentMaskParameter") {
                auto a = input(p, "Input");
                Graph::In i;
                i.node = a.node < 0 ? constant({}, 1) : a.node;
                bool c = kind[0] == 'C';
                const char* k[4] = {c ? "R" : "DefaultR", c ? "G" : "DefaultG", c ? "B" : "DefaultB", c ? "A" : "DefaultA"};
                for (int q = 0; q < 4; ++q) if (on(k[q]) && q < std::max(a.picks, 1)) i.pick[i.picks++] = a.pick[q];
                if (!i.picks) return constant({}, 1);
                return make(Graph::Mask, {i}, i.picks);
            }
            if (kind == "StaticSwitch" || kind == "StaticSwitchParameter") {
                bool v = on("DefaultValue");
                if (auto f = set.flip.find(name()); f != set.flip.end()) v = f->second;
                auto a = input(p, v ? "A" : "B");
                return a.node < 0 ? constant({}, 1) : make(Graph::Mask, {a}, a.picks);
            }
            if (kind == "TextureCoordinate") {
                Graph::Node d;
                d.op = Graph::Coord;
                d.n = 2;
                if (auto f = p.find("CoordinateIndex"); f != p.end()) d.channel = Reader(f->second).i();
                float t = real("Tiling", 1);
                d.c[0] = real("UTiling", t);
                d.c[1] = real("VTiling", t);
                if (on("UnMirrorU") || on("UnMirrorV")) g.notes.insert("unmirrored coordinates");
                g.nodes.push_back(d);
                return int(g.nodes.size()) - 1;
            }
            if (kind == "Panner" || kind == "Rotator" || kind == "BumpOffset") {
                if (kind != "BumpOffset") g.flags |= Moving;
                auto a = input(p, "Coordinate");
                if (a.node < 0) { Graph::Node d; d.op = Graph::Coord; d.n = 2; d.c[0] = d.c[1] = 1; g.nodes.push_back(d); a = pass(int(g.nodes.size()) - 1); }
                if (kind == "Panner") if (auto t = input(p, "Time"); t.node >= 0) { // some use a fixed time to put a picture in its place
                    int move = make(Graph::Mul, {t, pass(constant({real("SpeedX", 0), real("SpeedY", 0)}, 2))}, 2);
                    return make(Graph::Add, {a, pass(move)}, 2);
                }
                if (kind != "BumpOffset") g.waves = true;
                return make(Graph::Mask, {a}, a.picks);
            }
            if (kind.starts_with("TextureSample") || kind.starts_with("AntialiasedTexture") || kind == "FlipBookSample" || kind == "MeterTexture" || kind.starts_with("TdTexture")) {
                Object t;
                if (auto f = p.find("Texture"); f != p.end()) { auto [q, n] = m.lib.resolve(pkg, Reader(f->second).i()); t = {q, n}; }
                if (auto f = set.texture.find(name()); f != set.texture.end() && kind.find("Param") != std::string::npos) t = f->second;
                if (!t) { g.notes.insert("texture missing"); g.flags |= Doubtful; return constant({.5f, .5f, .5f, 1}, 4); }
                auto type = t.pkg->type(t.id);
                if (type == "TextureCube") {
                    g.flags |= ReadsCube;
                    if (t.path().ends_with("outdoors.cm_genericoutdoors") && m.chapterCube) t = m.chapterCube; // copies inside the maps have no package name
                    V c = m.store.cube(t);
                    int q = constant({c.x, c.y, c.z, 1}, 4);
                    const bool own = t.id == m.chapterCube.id && t.pkg == m.chapterCube.pkg;
                    if (own) g.cubes.push_back(q);
                    if (own || t.path().find("m_genericcubemaps.sp") != std::string::npos) g.cityCubes.push_back(q); // the pictures of the cities, not the small ones that only make metal glitter
                    return q;
                }
                if (type != "Texture2D" && type != "ShadowMapTexture2D" && type != "LightMapTexture2D") { g.notes.insert("texture is a " + type); g.flags |= Moving; return constant({.2f, .2f, .2f, 1}, 4); }
                Graph::Node d;
                d.op = Graph::Sample;
                d.n = 4;
                d.tex = m.store.get(t);
                if (d.tex->info.mips.empty()) { g.notes.insert("texture: " + d.tex->info.error.substr(0, 60)); g.flags |= Doubtful; return constant({.5f, .5f, .5f, 1}, 4); }
                d.in[0] = input(p, "Coordinates");
                if (d.in[0].node < 0) { Graph::Node e; e.op = Graph::Coord; e.n = 2; e.c[0] = e.c[1] = 1; g.nodes.push_back(e); d.in[0] = pass(int(g.nodes.size()) - 1); }
                g.nodes.push_back(d);
                return int(g.nodes.size()) - 1;
            }
            if (kind == "Fresnel") {
                float e = real("Exponent", 3), b = real("BaseReflectFraction", 0);
                g.flags |= Moving;
                int q = constant({b + (1 - b) * powf(1 - .7071f, e)}, 1);
                g.rims.push_back({q, e, b});
                return q;
            }
            if (kind == "ReflectionVector" || kind == "CameraVector" || kind == "LightVector") { g.flags |= Moving; int q = constant({.5f, 0, .7071f}, 3); if (kind != "LightVector") g.eyes.push_back(kind[0] == 'C' ? q : -q - 1); return q; }
            if (kind == "Transform" || kind == "TransformPosition") { auto a = input(p, "Input"); return a.node < 0 ? constant({0, 0, 1}, 3) : make(Graph::Mask, {a}, a.picks); }
            if (kind == "VertexColor") { Graph::Node d; d.op = Graph::VertexColour; d.n = 4; g.nodes.push_back(d); return int(g.nodes.size()) - 1; }
            if (kind == "Time") { g.flags |= Moving; return constant({0}, 1); }
            if (kind == "PixelDepth" || kind == "SceneDepth" || kind == "DestDepth") { g.flags |= Moving; return constant({4000}, 1); }
            if (kind == "DepthBiasedAlpha" || kind == "DepthBiasedBlend" || kind == "DestColor" || kind == "SceneTexture" || kind == "ScreenPosition") { g.flags |= Moving; return constant({.5f, .5f, .5f, 1}, 4); }
            g.notes.insert("unknown step " + kind);
            g.flags |= Doubtful;
            for (const char* k : {"Input", "A", "Coordinates"}) if (auto a = input(p, k); a.node >= 0) return make(Graph::Mask, {a}, a.picks);
            return constant({.5f, .5f, .5f, 1}, 4);
        }
    };

    static constexpr int block = 1024;
    // values of all nodes at n places given by their coordinates (the chosen channel; the others stand still)
    static void run(const Graph& g, int channel, const float* u, const float* v, int n, std::vector<Values>& val, float step, const std::array<std::vector<float>, 4>* vertex = nullptr, float still = .5f) {
        val.resize(g.nodes.size());
        for (size_t i = 0; i < g.nodes.size(); ++i) {
            auto& d = g.nodes[i];
            auto& o = val[i].c;
            for (int c = 0; c < 4; ++c) o[c].resize(block);
            auto in = [&](int k, int c) -> const float* { auto& q = d.in[k]; return val[q.node].c[q.pick[q.picks == 1 ? 0 : std::min(c, q.picks - 1)]].data(); };
            auto each = [&](auto f) { for (int c = 0; c < d.n; ++c) { float* r = o[c].data(); f(c, r); } };
            switch (d.op) {
            case Graph::Const: each([&](int c, float* r) { std::fill_n(r, n, d.c[c]); }); break;
            case Graph::Coord:
                for (int k = 0; k < n; ++k) {
                    o[0][k] = (d.channel == channel ? u[k] : still) * d.c[0];
                    o[1][k] = (d.channel == channel ? v[k] : still) * d.c[1];
                }
                break;
            case Graph::Sample: {
                auto &t = *d.tex;
                auto& mips = t.info.mips;
                const float *x = in(0, 0), *y = in(0, 1);
                float lod = step > 0 ? .5f * log2f(std::max(step * step * fabsf(d.du * d.dv) * mips[0].w * mips[0].h, 1e-9f)) : 0;
                bool even = step > 0 && d.du == 0 && d.dv == 0;
                auto& m = mips[even ? mips.size() - 1 : std::clamp(int(lod + .5f), 0, int(mips.size()) - 1)];
                for (int k = 0; k < n; ++k) {
                    float a = x[k] * m.w - .5f, b = y[k] * m.h - .5f;
                    if (t.info.clampX) a = std::clamp(a, 0.f, m.w - 1.f);
                    if (t.info.clampY) b = std::clamp(b, 0.f, m.h - 1.f);
                    float fa = floorf(a), fb = floorf(b), s = a - fa, w = b - fb;
                    int i0 = ((int(fa) % m.w) + m.w) % m.w, j0 = ((int(fb) % m.h) + m.h) % m.h, i1 = i0 + 1 == m.w ? 0 : i0 + 1, j1 = j0 + 1 == m.h ? 0 : j0 + 1;
                    const Pixel &p = m.p[size_t(j0) * m.w + i0], &q = m.p[size_t(j0) * m.w + i1], &e = m.p[size_t(j1) * m.w + i0], &f = m.p[size_t(j1) * m.w + i1];
                    float w0 = (1 - s) * (1 - w), w1 = s * (1 - w), w2 = (1 - s) * w, w3 = s * w;
                    o[0][k] = t.curve[0][p.r] * w0 + t.curve[0][q.r] * w1 + t.curve[0][e.r] * w2 + t.curve[0][f.r] * w3;
                    o[1][k] = t.curve[1][p.g] * w0 + t.curve[1][q.g] * w1 + t.curve[1][e.g] * w2 + t.curve[1][f.g] * w3;
                    o[2][k] = t.curve[2][p.b] * w0 + t.curve[2][q.b] * w1 + t.curve[2][e.b] * w2 + t.curve[2][f.b] * w3;
                    o[3][k] = t.curve[3][p.a] * w0 + t.curve[3][q.a] * w1 + t.curve[3][e.a] * w2 + t.curve[3][f.a] * w3;
                }
                break;
            }
            case Graph::Add: each([&](int c, float* r) { auto *a = in(0, c), *b = in(1, c); for (int k = 0; k < n; ++k) r[k] = a[k] + b[k]; }); break;
            case Graph::Sub: each([&](int c, float* r) { auto *a = in(0, c), *b = in(1, c); for (int k = 0; k < n; ++k) r[k] = a[k] - b[k]; }); break;
            case Graph::Mul: each([&](int c, float* r) { auto *a = in(0, c), *b = in(1, c); for (int k = 0; k < n; ++k) r[k] = a[k] * b[k]; }); break;
            case Graph::Div: each([&](int c, float* r) { auto *a = in(0, c), *b = in(1, c); for (int k = 0; k < n; ++k) r[k] = fabsf(b[k]) > 1e-9f ? a[k] / b[k] : 0; }); break;
            case Graph::Lerp: each([&](int c, float* r) { auto *a = in(0, c), *b = in(1, c), *t = in(2, c); for (int k = 0; k < n; ++k) r[k] = a[k] + (b[k] - a[k]) * t[k]; }); break;
            case Graph::Pow: each([&](int c, float* r) { auto *a = in(0, c), *b = in(1, 0); for (int k = 0; k < n; ++k) r[k] = powf(std::max(fabsf(a[k]), 1e-6f), b[k]); }); break;
            case Graph::Clamp: each([&](int c, float* r) { auto *a = in(0, c), *b = in(1, c), *t = in(2, c); for (int k = 0; k < n; ++k) r[k] = std::min(std::max(a[k], b[k]), t[k]); }); break;
            case Graph::OneMinus: each([&](int c, float* r) { auto* a = in(0, c); for (int k = 0; k < n; ++k) r[k] = 1 - a[k]; }); break;
            case Graph::Abs: each([&](int c, float* r) { auto* a = in(0, c); for (int k = 0; k < n; ++k) r[k] = fabsf(a[k]); }); break;
            case Graph::Floor: each([&](int c, float* r) { auto* a = in(0, c); for (int k = 0; k < n; ++k) r[k] = floorf(a[k]); }); break;
            case Graph::Ceil: each([&](int c, float* r) { auto* a = in(0, c); for (int k = 0; k < n; ++k) r[k] = ceilf(a[k]); }); break;
            case Graph::Frac: each([&](int c, float* r) { auto* a = in(0, c); for (int k = 0; k < n; ++k) r[k] = a[k] - floorf(a[k]); }); break;
            case Graph::Sqrt: each([&](int c, float* r) { auto* a = in(0, c); for (int k = 0; k < n; ++k) r[k] = sqrtf(std::max(a[k], 0.f)); }); break;
            case Graph::Sin: each([&](int c, float* r) { auto* a = in(0, c); for (int k = 0; k < n; ++k) r[k] = sinf(a[k]); }); break;
            case Graph::Cos: each([&](int c, float* r) { auto* a = in(0, c); for (int k = 0; k < n; ++k) r[k] = cosf(a[k]); }); break;
            case Graph::Dot: {
                std::fill_n(o[0].data(), n, 0.f);
                for (int c = 0; c < d.channel; ++c) { auto *a = in(0, c), *b = in(1, c); for (int k = 0; k < n; ++k) o[0][k] += a[k] * b[k]; }
                break;
            }
            case Graph::Cross:
                for (int c = 0; c < 3; ++c) { auto *a = in(0, (c + 1) % 3), *b = in(1, (c + 2) % 3), *e = in(0, (c + 2) % 3), *f = in(1, (c + 1) % 3); for (int k = 0; k < n; ++k) o[c][k] = a[k] * b[k] - e[k] * f[k]; }
                break;
            case Graph::Append: { int a = d.in[0].picks; each([&](int c, float* r) { std::copy_n(c < a ? in(0, c) : in(1, c - a), n, r); }); break; }
            case Graph::Mask: each([&](int c, float* r) { std::copy_n(in(0, c), n, r); }); break;
            case Graph::Desat: {
                const float *a = in(0, 0), *b = in(0, 1), *e = in(0, 2), *t = in(1, 0);
                for (int k = 0; k < n; ++k) { float l = a[k] * d.c[0] + b[k] * d.c[1] + e[k] * d.c[2]; o[0][k] = a[k] + (l - a[k]) * t[k]; o[1][k] = b[k] + (l - b[k]) * t[k]; o[2][k] = e[k] + (l - e[k]) * t[k]; }
                break;
            }
            case Graph::If: {
                const float *a = in(0, 0), *b = in(1, 0);
                each([&](int c, float* r) { const float *x = in(2, c), *y = in(3, c), *z = in(4, c); for (int k = 0; k < n; ++k) r[k] = a[k] > b[k] + 1e-5f ? x[k] : a[k] < b[k] - 1e-5f ? z[k] : y[k]; });
                break;
            }
            case Graph::VertexColour: each([&](int c, float* r) { if (vertex) std::copy_n((*vertex)[c].data(), n, r); else std::fill_n(r, n, 1.f); }); break;
            case Graph::Norm:
                each([&](int c, float* r) { for (int k = 0; k < n; ++k) { float s = 0; for (int q = 0; q < d.n; ++q) s += in(0, q)[k] * in(0, q)[k]; r[k] = in(0, c)[k] / sqrtf(std::max(s, 1e-12f)); } });
                break;
            }
        }
    }

    void bake(size_t number) {
        auto& b = all[number];
        auto& o = b.out;
        o.colour = o.glow = none;
        o.uv[0] = o.uv[1] = 1;
        for (float& v : o.tint) v = .5f;
        if (b.name.starts_with("b_")) o.flags |= Building;
        if (b.name.starts_with("l_skydome.") || b.name.starts_with("l_sun.")) o.flags |= Sky;
        if (b.name.starts_with("m_advertisement.") || b.name.starts_with("m_logos.")) o.flags |= Billboard;
        try { work(b); } catch (const std::exception& e) { b.notes.push_back(std::string("failed: ") + e.what()); o.flags |= Doubtful; }
    }
    // the formulas of one material that matter here
    struct Built {
        Graph g;
        enum Which { Diffuse, Glow, Holes, Specular, DiffusePower, SpecularPower, Opacity, Through, ThroughColour, Count };
        struct Out { Graph::In in; std::array<float, 3> still{}; bool used = false; } out[Count];
        float clip = .3333f;
        bool additive = false;
        float take(const std::vector<Values>& val, int which, int c, int k) const { auto& q = out[which]; return q.used ? val[q.in.node].c[q.in.pick[q.in.picks == 1 ? 0 : std::min(c, q.in.picks - 1)]][k] : q.still[c]; }
    };
    bool read(Baked& b, Built& m) {
        auto& o = b.out;
        Settings set;
        auto [p0, i0] = lib.resolve(*b.from.pkg, b.from.id);
        Object mat = parentOf({p0, i0}, set, b.notes);
        if (!mat) { b.notes.push_back("no material " + b.name); o.flags |= Doubtful; return false; }
        auto p = properties(mat);
        auto word = [&](const char* k) { auto f = p.find(k); if (f == p.end()) return std::string(); Reader r = f->second; return mat.pkg->name(r); };
        auto on = [&](const char* k) { auto f = p.find(k); return f != p.end() && Reader(f->second).i() != 0; };
        auto blend = word("BlendMode"), model = word("LightingModel");
        if (blend == "BLEND_Translucent" || blend == "BLEND_Additive" || blend == "BLEND_Modulate") o.flags |= SeeThrough;
        if (blend == "BLEND_Masked") o.flags |= CutOut;
        if (model == "MLM_Unlit") o.flags |= Unlit;
        if (on("TwoSided")) o.flags |= TwoSided;
        m.additive = blend == "BLEND_Additive";
        Builder build{*this, mat, set, m.g};
        const char* inputs[Built::Count] = {"DiffuseColor", "EmissiveColor", "OpacityMask", "SpecularColor", "DiffusePower", "SpecularPower", "Opacity", "TwoSidedLightingMask", "TwoSidedLightingColor"};
        m.out[Built::Holes].still = m.out[Built::DiffusePower].still = m.out[Built::Opacity].still = m.out[Built::ThroughColour].still = {1, 1, 1};
        m.out[Built::SpecularPower].still = {15, 15, 15};
        for (int k = 0; k < Built::Count; ++k) {
            auto f = p.find(inputs[k]);
            if (f == p.end() || k == Built::Holes && !(o.flags & CutOut) || k == Built::Opacity && !(o.flags & SeeThrough)) continue;
            Reader r = f->second;
            auto e = fields(*mat.pkg, r);
            if (auto u = e.find("UseConstant"); u != e.end() && Reader(u->second).i()) {
                auto c = e.find("Constant");
                if (c == e.end()) continue;
                if (c->second.bytes.size() == 4 && (k == Built::Diffuse || k == Built::Glow || k == Built::Specular || k == Built::ThroughColour)) { auto q = Reader(c->second).get<std::array<uint8_t, 4>>(); m.out[k].still = {toLinear(q[2] / 255.f), toLinear(q[1] / 255.f), toLinear(q[0] / 255.f)}; }
                else { float v = Reader(c->second).get<float>(); m.out[k].still = {v, v, v}; }
                continue;
            }
            uint32_t before = m.g.flags;
            m.g.flags = 0;
            m.out[k].in = build.input(e);
            if (k < 2) o.flags |= m.g.flags;
            m.g.flags |= before;
            m.out[k].used = m.out[k].in.node >= 0;
        }
        for (auto& n : m.g.notes) b.notes.push_back(n);
        if (auto f = p.find("OpacityMaskClipValue"); f != p.end()) m.clip = Reader(f->second).get<float>();
        return true;
    }
    void work(Baked& b) {
        auto& o = b.out;
        Built m;
        if (!read(b, m)) return;
        auto& g = m.g;
        for (auto& n : g.nodes) if (n.op == Graph::VertexColour) { b.notes.push_back("vertex colour"); break; }

        // which coordinates does each texture use, and how often does it repeat along them
        std::vector<Values> val;
        std::set<int> channels;
        for (auto& n : g.nodes) if (n.op == Graph::Coord) channels.insert(n.channel);
        if (channels.empty()) channels.insert(0);
        int best = *channels.begin();
        double most = -1;
        struct Result { std::vector<Colour> colour, glow; int w = 4, h = 4, fineW = 4, fineH = 4; float uv[2]{1, 1}; } result;
        for (int ch : channels) {
            float u[3] = {.013f, 1.013f, .013f}, v[3] = {.017f, .017f, 1.017f};
            for (auto& n : g.nodes) n.du = n.dv = 0;
            run(g, ch, u, v, 3, val, 0);
            std::vector<std::array<float, 2>> rate;
            for (auto& n : g.nodes) {
                if (n.op != Graph::Sample) continue;
                auto &q = n.in[0];
                auto &x = val[q.node].c[q.pick[0]], &y = val[q.node].c[q.picks > 1 ? q.pick[1] : q.pick[0]];
                float a = std::max(fabsf(x[1] - x[0]), fabsf(x[2] - x[0])), c = std::max(fabsf(y[2] - y[0]), fabsf(y[1] - y[0]));
                n.du = a;
                n.dv = c;
                if (a > 1e-4f && c > 1e-4f) rate.push_back({a, c});
            }
            // one repeat of the result: the longest period of all, lengthened a little if the others do not fit into it
            float period[2] = {1, 1};
            for (int k = 0; k < 2 && !rate.empty(); ++k) {
                float low = 1e30f;
                for (auto& r : rate) low = std::min(low, r[k]);
                int times = 1;
                for (; times <= 8; ++times) {
                    bool fits = true;
                    for (auto& r : rate) { float q = r[k] / low * times; fits &= fabsf(q - roundf(q)) < .02f * q; }
                    if (fits) break;
                }
                if (times > 8) { times = 1; o.flags |= Doubtful; b.notes.push_back("repeats do not fit together"); }
                period[k] = times / low;
            }
            float need[2] = {4, 4};
            for (auto& n : g.nodes) if (n.op == Graph::Sample && n.du > 1e-4f && n.dv > 1e-4f) { need[0] = std::max(need[0], n.du * period[0] * n.tex->info.mips[0].w); need[1] = std::max(need[1], n.dv * period[1] * n.tex->info.mips[0].h); }
            const int top = o.flags & Billboard ? 2 * store.limit : b.name.starts_with("p_") && g.cityCubes.empty() ? store.limit / 2 : store.limit; // writing must stay readable, props are small
            auto fit = [&](float x, int top) { int s = 4; while (s < x * .75f && s < top) s *= 2; return s; };
            Result r;
            r.w = fit(need[0], top);
            r.h = fit(need[1], top);
            r.fineW = fit(need[0] * 4 / 3, 1024);
            r.fineH = fit(need[1] * 4 / 3, 1024);
            r.uv[0] = 1 / period[0];
            r.uv[1] = 1 / period[1];
            size_t n = size_t(r.w) * r.h;
            r.colour.resize(n);
            r.glow.resize(n);
            float step = sqrtf(period[0] * period[1] / float(n));
            std::vector<float> pu(block), pv(block);
            double sum = 0, square = 0;
            for (size_t at = 0; at < n; at += block) {
                int count = int(std::min<size_t>(block, n - at));
                for (int k = 0; k < count; ++k) { size_t i = at + k; pu[k] = (float(i % r.w) + .5f) / r.w * period[0]; pv[k] = (float(i / r.w) + .5f) / r.h * period[1]; }
                run(g, ch, pu.data(), pv.data(), count, val, step);
                for (int k = 0; k < count; ++k) {
                    auto &c = r.colour[at + k], &e = r.glow[at + k];
                    c = {lit(m, val, 0, k), lit(m, val, 1, k), lit(m, val, 2, k), m.take(val, Built::Holes, 0, k) >= m.clip ? 1.f : 0.f};
                    e = {good(m.take(val, Built::Glow, 0, k)), good(m.take(val, Built::Glow, 1, k)), good(m.take(val, Built::Glow, 2, k)), 1};
                    double l = sqrt(c.r + c.g + c.b + e.r + e.g + e.b);
                    sum += l;
                    square += l * l;
                }
            }
            double spread = square / n - sum / n * (sum / n);
            if (spread > most * 1.1) { most = spread; best = ch; result = std::move(r); }
        }
        if (!g.cityCubes.empty() && !g.waves && !(o.flags & (SeeThrough | Sky))) reflect(b, m, best, 1 / result.uv[0], 1 / result.uv[1], std::min(result.w, 256), std::min(result.h, 256));
        if (channels.size() > 1) b.notes.push_back("several sets of coordinates");
        b.channel = best;
        o.uv[0] = result.uv[0];
        o.uv[1] = result.uv[1];
        o.uvDensity = .5f * log2f(std::max(o.uv[0] * o.uv[1], 1e-12f));
        b.w = result.w;
        b.h = result.h;
        b.fineW = result.fineW;
        b.fineH = result.fineH;
        V a = pack(result.colour, o.tint, b.colour, b.w, b.h, b.mips, (o.flags & CutOut) != 0), e = pack(result.glow, o.glowTint, b.glow, b.w, b.h, b.glowMips, false);
        if (o.flags & Unlit) { // all of it is glow already
            b.colour.clear();
            for (float& t : o.tint) t = 0;
            a = {};
        }
        if (e.x + e.y + e.z > 1e-4f) o.flags |= Glowing;
        o.mean[0] = a.x + e.x; o.mean[1] = a.y + e.y; o.mean[2] = a.z + e.z;
    }
    // picture = tint * texture, the tint being the largest value of each channel
    static V pack(std::vector<Colour>& c, float* tint, std::vector<uint8_t>& texels, int w, int h, int& mips, bool holes) {
            V hi{}, lo{1e30f, 1e30f, 1e30f}, mean{};
            bool gap = false;
            float weight = 0;
            for (auto& q : c) {
                gap |= q.a < .5f;
                if (holes && q.a < .5f) continue;
                hi = {std::max(hi.x, q.r), std::max(hi.y, q.g), std::max(hi.z, q.b)};
                lo = {std::min(lo.x, q.r), std::min(lo.y, q.g), std::min(lo.z, q.b)};
                mean = mean + V{q.r, q.g, q.b};
                ++weight;
            }
            mean = mean * (1 / std::max(weight, 1.f));
            V d = hi - lo;
            if (std::max({d.x, d.y, d.z}) < .004f * std::max({hi.x, hi.y, hi.z, .05f}) && !(holes && gap)) { tint[0] = mean.x; tint[1] = mean.y; tint[2] = mean.z; return mean; }
            float t[3] = {hi.x, hi.y, hi.z}, top = std::max({hi.x, hi.y, hi.z, 1e-4f});
            for (int k = 0; k < 3; ++k) tint[k] = std::max(t[k], top * .02f);
            for (auto& q : c) { q.r /= tint[0]; q.g /= tint[1]; q.b /= tint[2]; }
            texels = encode(std::move(c), w, h, holes, mips);
            return mean;
    }
    // colour in the light of one place: three directions at the same angle to the flat surface: cos^2 = 1/3 each, the light holds that third
    static float good(float x) { return x > 0 && x < 1e6f ? x : 0.f; }
    static float lit(const Built& m, const std::vector<Values>& val, int q, int k) {
        float power = m.take(val, Built::DiffusePower, 0, k), shine = std::max(m.take(val, Built::SpecularPower, 0, k), 0.f);
        float gleam = powf(.766f, shine + 1) + 2 * powf(.26f, shine + 1); // what a usual direction of view sees (40 degrees beside one of the three lights); a sharp highlight is almost never seen
        float through = sat(m.take(val, Built::Through, q, k) * m.take(val, Built::ThroughColour, q, k)); // awnings, leaves: lit from all sides
        float share = 3 * ((power == 1 ? 1 / 3.f : powf(1 / 3.f, power)) * (1 - through) + through) * (1 + power) / 2;
        return good(m.take(val, Built::Diffuse, q, k) * share + good(m.take(val, Built::Specular, q, k)) * gleam * (1 - through));
    }
    // how does the material answer to other values of the cube and other angles of view?
    void reflect(Baked& b, Built& m, int channel, float du, float dv, int w, int h) {
        auto g = m.g; // values are changed
        std::swap(g, m.g);
        auto& n = m.g.nodes;
        const float mean[3] = {n[m.g.cityCubes[0]].c[0], n[m.g.cityCubes[0]].c[1], n[m.g.cityCubes[0]].c[2]};
        std::vector<float> u(block), v(block);
        std::vector<Values> val;
        auto cubeIs = [&](float x) { for (int c : m.g.cityCubes) for (int k = 0; k < 3; ++k) n[c].c[k] = x; };
        auto rimIs = [&](float cosine) { for (auto& r : m.g.rims) n[r.node].c[0] = r.base + (1 - r.base) * powf(1 - cosine, r.power); };
        size_t places = size_t(w) * h;
        auto draw = [&](bool glow, int step, std::vector<Colour>& out) {
            out.clear();
            for (size_t at = 0; at < places; at += size_t(block) * step) {
                int count = int(std::min<size_t>(block, (places - at + step - 1) / step));
                for (int k = 0; k < count; ++k) { size_t i = at + size_t(k) * step; u[k] = (float(i % w) + .5f) / w * du; v[k] = (float(i / w) + .5f) / h * dv; }
                run(m.g, channel, u.data(), v.data(), count, val, sqrtf(du * dv / float(places)));
                for (int k = 0; k < count; ++k) { float c[3]; for (int q = 0; q < 3; ++q) c[q] = glow ? good(m.take(val, Built::Glow, q, k)) : lit(m, val, q, k); out.push_back({c[0], c[1], c[2], 1}); }
            }
        };
        auto change = [](const std::vector<Colour>& x, const std::vector<Colour>& y) { double s = 0; for (size_t i = 0; i < x.size(); ++i) s += y[i].r + y[i].g + y[i].b - x[i].r - x[i].g - x[i].b; return s / std::max<size_t>(x.size(), 1); };
        std::vector<Colour> dark, full, part;
        const int coarse = std::max(1, w * h / 4096) | 1;
        double best = 0;
        for (int glow = 0; glow < 2; ++glow) {
            if (glow == 0 && b.out.flags & Unlit) continue;
            cubeIs(0); draw(glow, coarse, dark);
            cubeIs(1); draw(glow, coarse, full);
            double d = change(dark, full);
            if (d > best * 1.0001) { best = d; b.mirror.glow = glow; }
        }
        if (best > .003) {
            bool glow = b.mirror.glow;
            double at[2];
            for (int k = 0; k < 2; ++k) { rimIs(k ? 0.f : 1.f); cubeIs(0); draw(glow, coarse, dark); cubeIs(1); draw(glow, coarse, full); at[k] = std::max(change(dark, full), 0.); }
            rimIs(.7071f);
            b.mirror.facing = float(at[0] / best);
            b.mirror.edge = float(at[1] / best);
            b.mirror.power = m.g.rims.empty() ? 1.f : m.g.rims[0].power;
            cubeIs(0); draw(glow, coarse, dark);
            cubeIs(.7f); draw(glow, coarse, part);
            const float six = .117649f; // .7^6
            b.mirror.bright = sat(float((.7 - change(dark, part) / best) / (.7 - six)));
            for (int k = 0; k < 3; ++k) b.mirror.rest[k] = mean[k] * (1 - b.mirror.bright) + powf(mean[k], 6) * b.mirror.bright;
            cubeIs(0); draw(glow, 1, dark);
            cubeIs(1); draw(glow, 1, full);
            for (size_t i = 0; i < places; ++i) full[i] = {std::max(full[i].r - dark[i].r, 0.f), std::max(full[i].g - dark[i].g, 0.f), std::max(full[i].b - dark[i].b, 0.f), 1};
            b.shineW = w; b.shineH = h;
            pack(full, b.mirror.tint, b.shine, w, h, b.shineMips, false);
        }
        std::swap(g, m.g);
    }
};
} // namespace city
