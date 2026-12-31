// city <CookedPC> <out.city> <map>_p        one chapter or time trial: the persistent map and the level parts of its own list
//      ... <out.pack> ...                   the same, as the game reads it (src/render/city_file.h)
// city <CookedPC> <out.city> <level parts...>
// city <CookedPC> <folder> all               every chapter and time trial, one after the other; what is there and up to date stays. Prints "@ done of all name" for a progress bar
// Prepares the static city for the reflection rays: see FORMAT.md. Runs on the player's PC, reads the installed maps, changes nothing.
#include "pack_file.h"
#include "../../src/render/city_cache.h"
#include "glass.h"
#include "bsp.h"
#include "sky.h"
#include "world.h"
#include <chrono>
#include <windows.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")
using namespace city;
using Clock = std::chrono::steady_clock;

static const bool talk = getenv("CITY_TELL") != nullptr;
static double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }
static std::atomic<bool> starved; // a request for memory was refused: many places go on without one mesh or picture then, but such a scene must not be kept
static bool isMap(const fs::path& p) { return low(bake::pathText(p.extension())) == ".me1"; }

// What the tool would make now, against what is there.
struct Present {
    const Library& lib;
    std::map<std::string, const fs::path*> names; // as they are kept in a file
    std::map<fs::path, Source> seen;
    explicit Present(const Library& l) : lib(l) {
        for (auto& [stem, path] : lib.stems) names[brief("?" + stem)] = names[brief(low(bake::pathText(path.lexically_relative(lib.root))))] = &path;
    }
    // Is this file whole, and would it be the same again? The texels and trees in it are looked at by the game, which reads them anyway: it takes a
    // damaged file away, and then it is made anew here.
    bool fresh(const fs::path& file) try {
        using namespace ub::city;
        std::ifstream f(file, std::ios::binary | std::ios::ate);
        const int64_t size = f.tellg();
        FileHead h{};
        if (size < int64_t(sizeof h) || !f.seekg(0).read(reinterpret_cast<char*>(&h), sizeof h) || Wrong(h, uint64_t(size))) return false;
        std::vector<char> head(h.head);
        Tables t;
        if (!f.seekg(0).read(head.data(), head.size()) || !t.Look(head.data())) return false;
        std::vector<Source> s(h.sources);
        const size_t bytes = s.size() * sizeof(Source);
        if (s.empty() || !f.seekg(size - int64_t(bytes)).read(reinterpret_cast<char*>(s.data()), bytes) || Sum(s.data(), bytes) != h.sourceSum || s[0].size != revision) return false;
        for (size_t i = 1; i < s.size(); ++i) {
            const bool missing = s[i].name[0] == '?';
            const auto p = names.find({s[i].name, strnlen(s[i].name, sizeof s[i].name)});
            if (missing != (p == names.end())) return false; // it came, or it went
            if (missing) continue;
            auto [q, first] = seen.try_emplace(*p->second);
            if (first) q->second = sourceOf(lib.root, *p->second);
            if (memcmp(&q->second, &s[i], sizeof(Source))) return false;
        }
        return true;
    } catch (const std::exception&) { return false; }
};
// a persistent map: its own list says which parts belong to it
static void partsOf(Library& lib, const std::string& map, std::vector<std::string>& names) {
    names.push_back(map);
    const auto read = lib.open(lib.stems.at(map));
    if (!read) return;
    const Package& pkg = *read;
    for (int k = 1; k < int(pkg.objects.size()); ++k)
        if (pkg.type(k).starts_with("LevelStreaming")) try {
            pkg.properties(k, [&](const auto& n, Reader v) {
                if (n != "PackageName") return;
                auto s = low(pkg.name(v));
                if (s.ends_with("_aud") || s.ends_with("_mus") || s.ends_with("_mus_")) return;
                auto f = lib.stems.find(s);
                if (f == lib.stems.end()) lib.missing.insert(s); // when it comes, the scene is made again
                else if (isMap(f->second) && std::find(names.begin(), names.end(), s) == names.end()) names.push_back(s);
            });
        } catch (const std::exception&) {}
}

// Anything but 0: nothing was written, and what was there before is still there. last: see Output::finish
static int make(const fs::path& cooked, const fs::path& target, const std::vector<std::string>& want, bool pack, void (*last)(const fs::path&) = nullptr) try {
    starved = false;
    auto begin = Clock::now(), step = begin;
    auto memory = [](bool most) { PROCESS_MEMORY_COUNTERS m{sizeof m}; GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m); return (most ? m.PeakPagefileUsage : m.PagefileUsage) / 1048576.; };
    auto lap = [&](const char* what) { printf("%-34s %6.2f s   %5.0f MiB in use, %5.0f at most\n", what, since(step), memory(false), memory(true)); step = Clock::now(); };
    Library lib(cooked);
    std::vector<std::string> names;
    if (want.size() == 1 && low(want[0]).ends_with("_p") && lib.stems.count(low(want[0]))) partsOf(lib, low(want[0]), names);
    else for (auto& n : want) {
        auto s = low(n);
        if (lib.stems.count(s)) { names.push_back(s); continue; }
        for (auto& [stem, p] : lib.stems) if (stem.starts_with(s + "_") && isMap(p)) names.push_back(stem);
    }
    if (names.empty()) return printf("no such map\n"), 1;
    struct Loaded {
        std::unique_ptr<Package> pkg;
        std::vector<Placed> placed;
        std::vector<std::vector<uint32_t>> materials; // of each placed mesh, by section
        std::map<std::string, int> why;
    };
    std::vector<Loaded> in(names.size());
    parallel(names.size(), [&](size_t i) {
        auto& l = in[i];
        try {
            auto p = lib.stems.at(names[i]);
            l.pkg = lib.open(p.replace_extension(".me1"));
            if (!l.pkg) return;
            for (int k = 1; k < int(l.pkg->objects.size()); ++k) {
                if (l.pkg->type(k) != "StaticMeshComponent") continue;
                Placed q;
                std::string why;
                try {
                    if (readPlaced(*l.pkg, k, q, why)) l.placed.push_back(std::move(q));
                } catch (const std::exception& e) { why = std::string("rejected: ") + e.what(); }
                if (!why.empty()) ++l.why[why];
            }
            std::vector<Built> built;
            readBuilt(*l.pkg, built, l.why);
            for (auto& b : built) {
                Placed q;
                q.materials = {b.material};
                q.light = b.light;
                q.noLight = !b.light.kind;
                q.place[0] = q.place[5] = q.place[10] = 1;
                q.built = std::make_shared<MeshData>(std::move(b.mesh));
                l.placed.push_back(std::move(q));
            }
        } catch (const std::exception& e) { lib.bad(names[i] + ", " + e.what()); }
    });
    if (!lib.broken.empty()) return printf("cannot read %s\n", lib.broken.c_str()), 1;
    lap("maps read");

    Scene s;
    std::map<std::string, int> why, meshOf;
    std::vector<MeshData> data;
    std::vector<std::vector<std::string>> slots; // material of each section of a mesh, by name
    Materials mats(lib);
    Environment env = environment(lib, names[0].ends_with("_p") ? names[0].substr(0, names[0].size() - 2) : names[0].substr(0, names[0].find('_')), mats.chapterCube);
    printf("chapter cube: %s\n", mats.chapterCube ? mats.chapterCube.path().c_str() : "none");
    for (auto& l : in)
        for (auto& q : l.placed) { // the material numbers inside a mesh belong to the package it is read from
            auto& m = l.materials.emplace_back();
            if (q.built) { m.push_back(mats.number(*l.pkg, q.materials[0])); continue; }
            auto own = meshMaterials(*l.pkg, q.mesh);
            for (size_t k = 0; k < own.size(); ++k) m.push_back(mats.number(*l.pkg, materialOf(q, own, k)));
        }
    parallel(mats.size(), [&](size_t i) { mats.bake(i); });
    lap("materials worked out");
    std::vector<Glazing> glazing(mats.size());
    parallel(mats.size(), [&](size_t i) { glazing[i] = survey(mats, i); });
    std::vector<std::array<float, 2>> largest(mats.size()); // the largest flat piece that carries a material, cm2, and the length of one unit of its texture coordinates there, cm
    std::vector<float> flatOf;               // of each section of a stored mesh
    mats.store.textures.clear();
    mats.store.held = 0;
    lap("glass found");
    std::map<std::pair<size_t, std::array<int, 3>>, size_t> setOf;
    std::vector<LightSet> sets;
    auto finish = [](Part& p, V v) {
        float a[3] = {v.x, v.y, v.z};
        for (int k = 0; k < 3; ++k) { p.lo[k] = std::min(p.lo[k], a[k]); p.hi[k] = std::max(p.hi[k], a[k]); }
    };
    for (size_t part = 0; part < in.size(); ++part) {
        auto& l = in[part];
        for (auto& [k, n] : l.why) why[k] += n;
        Part info{};
        strncpy_s(info.name, names[part].c_str(), _TRUNCATE);
        info.firstInstance = uint32_t(s.instances.size());
        for (int k = 0; k < 3; ++k) { info.lo[k] = 1e30f; info.hi[k] = -1e30f; }
        if (l.pkg) for (size_t at = 0; at < l.placed.size(); ++at) {
            auto& q = l.placed[at];
            auto& pkg = *l.pkg;
            // a mesh is stored once for each choice of texture coordinates its materials ask for
            auto name = q.built ? "built into " + names[part] + " " + std::to_string(at) : pkg.path(q.mesh);
            for (size_t k = 0; k < l.materials[at].size(); ++k) if (int c = mats[l.materials[at][k]].channel) name += "|" + std::to_string(k) + ":" + std::to_string(c);
            auto [slot, fresh] = meshOf.try_emplace(name, -1);
            if (fresh) try {
                auto m = q.built ? *q.built : readMesh(pkg, q.mesh);
                m.choose([&](size_t k) { return k < l.materials[at].size() ? mats[l.materials[at][k]].channel : 0; });
                Mesh o{uint32_t(s.positions.size() / 3), uint32_t(m.positions.size()), uint32_t(s.sections.size()), uint32_t(m.sections.size())};
                for (int k = 0; k < 3; ++k) { o.lo[k] = 1e30f; o.hi[k] = -1e30f; }
                for (size_t i = 0; i < m.positions.size(); ++i) {
                    float a[3] = {m.positions[i].x, m.positions[i].y, m.positions[i].z};
                    s.positions.insert(s.positions.end(), a, a + 3);
                    for (int k = 0; k < 3; ++k) { o.lo[k] = std::min(o.lo[k], a[k]); o.hi[k] = std::max(o.hi[k], a[k]); }
                    auto u16 = [](float f) { return uint16_t(sat(f) * 65535 + .5f); };
                    auto real = [](float f) { return fabsf(f) < 1e6f ? f : 0.f; }; // one mesh of Escape has places that are no number
                    s.vertices.push_back({real(m.uv[i][0].x), real(m.uv[i][0].y), u16(real(m.uv[i][m.light].x)), u16(real(m.uv[i][m.light].y))});
                }
                for (auto& c : m.sections) {
                    double area = 0, colour = 0, light = 0;
                    std::map<std::array<int, 4>, float> planes; // area of each flat piece
                    for (int t = 0; t < 3 * c.triangles; t += 3) {
                        uint32_t a = m.index[c.first + t], b = m.index[c.first + t + 1], d = m.index[c.first + t + 2];
                        V n = cross(m.positions[b] - m.positions[a], m.positions[d] - m.positions[a]);
                        const float twice = length(n);
                        area += twice;
                        if (twice > 0) { n = n * (1 / twice); planes[{int(roundf(n.x * 32)), int(roundf(n.y * 32)), int(roundf(n.z * 32)), int(roundf(dot(n, m.positions[a]) / 8))}] += twice / 2; }
                        auto det = [&](int ch) { UV x = m.uv[b][ch] - m.uv[a][ch], y = m.uv[d][ch] - m.uv[a][ch]; return fabs(double(x.x) * y.y - double(x.y) * y.x); };
                        colour += det(0);
                        light += det(m.light);
                    }
                    auto density = [&](double uv) { return uv > 0 && area > 0 ? float(.5 * log2(uv / area)) : -20.f; };
                    s.sections.push_back({uint32_t(s.indices.size()), uint32_t(c.triangles), density(colour), density(light)});
                    float most = 0;
                    for (auto& [k, a] : planes) most = std::max(most, a);
                    flatOf.push_back(most);
                    s.indices.insert(s.indices.end(), m.index.begin() + c.first, m.index.begin() + c.first + 3 * c.triangles);
                }
                slot->second = int(s.meshes.size());
                s.meshes.push_back(o);
                data.push_back(std::move(m));
            } catch (const std::exception& e) { ++why["mesh " + name + ": " + e.what()]; }
            if (slot->second < 0) continue;
            auto& m = data[slot->second];
            Instance o{};
            memcpy(o.place, q.place, sizeof o.place);
            o.mesh = slot->second;
            o.part = uint32_t(part);
            o.firstMaterial = uint32_t(s.instanceMaterials.size());
            s.instanceMaterials.insert(s.instanceMaterials.end(), l.materials[at].begin(), l.materials[at].end());
            o.lightTexture = o.firstLight = none;
            o.lightUV[0] = o.lightUV[1] = 1;
            for (float& v : o.light) v = 0;
            if (q.light.kind == 1) {
                o.firstLight = uint32_t(s.vertexLight.size());
                vertexLight(q.light, m.source, s.vertexLight);
            } else if (q.light.kind == 2) {
                auto [f, isNew] = setOf.try_emplace({part, q.light.texture}, sets.size());
                if (isNew) sets.push_back({&pkg, q.light.texture});
                sets[f->second].users.push_back({uint32_t(s.instances.size()), q.light});
                o.lightUV[0] = q.light.mul.x; o.lightUV[1] = q.light.mul.y; o.lightUV[2] = q.light.add.x; o.lightUV[3] = q.light.add.y;
            }
            auto& box = s.meshes[slot->second];
            { // how large is it in the world?
                const float* t = o.place;
                const float scale = powf(std::max(fabsf(dot(cross(V{t[0], t[4], t[8]}, V{t[1], t[5], t[9]}), V{t[2], t[6], t[10]})), 1e-9f), 2.f / 3);
                for (uint32_t k = 0; k < box.sections && k < l.materials[at].size(); ++k) if (auto& f = largest[l.materials[at][k]]; flatOf[box.firstSection + k] * scale > f[0]) f = {flatOf[box.firstSection + k] * scale, sqrtf(scale) * exp2f(-s.sections[box.firstSection + k].density)};
            }
            for (int c = 0; c < 8; ++c) {
                float x = c & 1 ? box.hi[0] : box.lo[0], y = c & 2 ? box.hi[1] : box.lo[1], z = c & 4 ? box.hi[2] : box.lo[2], *t = o.place;
                finish(info, {t[0] * x + t[1] * y + t[2] * z + t[3], t[4] * x + t[5] * y + t[6] * z + t[7], t[8] * x + t[9] * y + t[10] * z + t[11]});
            }
            s.instances.push_back(o);
        }
        info.instances = uint32_t(s.instances.size()) - info.firstInstance;
        if (l.pkg) for (int k = 1; k < int(l.pkg->objects.size()); ++k) {
            auto& c = l.pkg->type(k);
            if ((c == "PlayerStart" || c.find("heckpoint") != std::string::npos || c.find("heckPoint") != std::string::npos) && l.pkg->objects[k].flags & loaded) try {
                V at{};
                l.pkg->properties(k, [&](const auto& n, Reader v) { if (n == "Location") at = v.get<V>(); });
                if (dot(at, at) > 0) s.points.insert(s.points.end(), {at.x, at.y, at.z});
            } catch (const std::exception&) {}
        }
        s.parts.push_back(info);
    }
    lap("geometry and vertex light");

    parallel(sets.size(), [&](size_t i) { sets[i].build(lib); });
    auto add = [&](std::vector<uint8_t>& t, int w, int h, int mips, int kind) {
        s.textures.push_back({uint32_t(w), uint32_t(h), uint32_t(mips), uint32_t(kind), uint32_t(s.texels.size()), uint32_t(t.size())});
        s.texels.insert(s.texels.end(), t.begin(), t.end());
        return uint32_t(s.textures.size() - 1);
    };
    size_t room = 0;
    for (auto& l : sets) room += l.texels.size();
    for (size_t i = 0; i < mats.size(); ++i) room += mats[i].colour.size() + mats[i].glow.size() + mats[i].shine.size();
    s.texels.reserve(room + size_t(skyWidth) * skyHeight * 4 + size_t(cubeWidth) * cubeHeight * 4);
    for (auto& l : sets) {
        if (!l.error.empty()) { ++why["light map: " + l.error]; continue; }
        uint32_t n = add(l.texels, l.w, l.h, l.mips, 4);
        for (size_t i = 0; i < l.users.size(); ++i) {
            auto& o = s.instances[l.users[i].first];
            o.lightTexture = n;
            o.light[0] = l.factor[i].x; o.light[1] = l.factor[i].y; o.light[2] = l.factor[i].z;
        }
        std::vector<uint8_t>().swap(l.texels);
    }
    for (auto& p : s.parts) { // the part's own bytes of light maps
        uint32_t lo = ~0u, hi = 0;
        for (uint32_t i = 0; i < p.instances; ++i) {
            uint32_t t = s.instances[p.firstInstance + i].lightTexture;
            if (t != none) { lo = std::min(lo, s.textures[t].offset); hi = std::max(hi, s.textures[t].offset + s.textures[t].bytes); }
        }
        if (hi) { p.firstLight = lo; p.lights = hi - lo; }
    }
    size_t lightBytes = s.texels.size();
    lap("light maps merged");

    uint32_t layers = 0, kinds[3]{};
    for (size_t i = 0; i < mats.size(); ++i) {
        auto& b = mats[i];
        const bool glass = glazing[i].glass(largest[i][0], largest[i][1]);
        if (glass) b.out.flags |= Glass;
        s.panes.push_back(paneOf(glazing[i], glass, layers, s.paneTexels));
        if (glass && windowGlass(b.name)) s.panes.back().flags |= Pane::Window;
        if (talk && windowMap(b.name)) printf("PAINT %u %s\n", s.panes.back().flags, b.name.c_str());
        ++kinds[s.panes.back().kind];
        if (talk && glazing[i].city) printf("CITY %d kind %u share %.4f body %.3f even %d same %d times %.2f sure %d strong %.3f power %.0f flat %.1f m2 unit %.0f cm flags %u w %d h %d %s\n", glass, s.panes.back().kind, glazing[i].share, glazing[i].body, glazing[i].even, glazing[i].same, glazing[i].times, glazing[i].sure, glazing[i].strong, glazing[i].power, largest[i][0] / 1e4f, largest[i][1], b.out.flags, b.w, b.h, b.name.c_str());
        Material o = b.out;
        o.colour = b.colour.empty() ? none : add(b.colour, b.w, b.h, b.mips, b.out.flags & CutOut ? 2 : 1);
        o.glow = b.glow.empty() ? none : add(b.glow, b.w, b.h, b.glowMips, 1);
        Mirror r = b.mirror;
        r.texture = b.shine.empty() ? none : add(b.shine, b.shineW, b.shineH, b.shineMips, 1);
        s.mirrors.push_back(r);
        o.name = uint32_t(s.names.size());
        s.names.insert(s.names.end(), b.name.c_str(), b.name.c_str() + b.name.size() + 1);
        s.materials.push_back(o);
        for (auto& e : b.notes) ++why["material: " + e];
    }
    printf("glass: %u materials with a mask (%.2f MiB), %u everywhere\n", kinds[Pane::Masked], s.paneTexels.size() / 1048576., kinds[Pane::Everywhere]);
    std::vector<std::pair<Placed*, const Package*>> domes;
    for (auto& l : in) for (auto& q : l.placed) if (!q.built) domes.push_back({&q, l.pkg.get()});
    auto sky = bakeSky(mats, domes);
    env.skyTexture = sky.empty() ? none : add(sky, skyWidth, skyHeight, 1, 3);
    if (mats.chapterCube) if (auto c = flatCube(lib, mats.chapterCube); !c.empty()) env.cubeTexture = add(c, cubeWidth, cubeHeight, 1, 3);
    s.environment.push_back(env);
    lap("sky");
    if (mats.chapterCube) {
        World w;
        w.s = std::move(s);
        float f = w.matchCube();
        s = std::move(w.s);
        for (float& c : s.environment[0].cubeScale) c = f;
        printf("scale to the cube %.3f\n", f);
    }
    s.sources.push_back({"tool", 0, revision, 0});
    for (auto& [path, q] : lib.used) {
        if (const auto now = sourceOf(lib.root, path); memcmp(&now, &q, sizeof q)) lib.broken = bake::pathText(path) + ", it is being changed";
        s.sources.push_back(q);
    }
    for (auto& n : lib.missing) { Source q{}; strncpy_s(q.name, brief("?" + n).c_str(), _TRUNCATE); s.sources.push_back(q); }
    if (!lib.broken.empty()) return printf("cannot read %s\n", lib.broken.c_str()), 1;
    if (starved) return printf("not enough memory\n"), 1;
    if (!s.sound()) return printf("the scene is not whole\n"), 1;
    if (!(pack ? savePack(s, target, last) : s.save(target))) return printf("cannot write %s\n", bake::pathText(target).c_str()), 1;
    lap("written");
    uint64_t placed = 0;
    uint32_t count[3]{};
    for (auto& i : s.instances) {
        ++count[i.lightTexture != none ? 0 : i.firstLight != none ? 1 : 2];
        for (uint32_t k = 0; k < s.meshes[i.mesh].sections; ++k) placed += s.sections[s.meshes[i.mesh].firstSection + k].triangles;
    }
    printf("parts %zu, instances %zu (light map %u, per vertex %u, none %u), triangles stored %zu placed %llu, meshes %zu, materials %zu, textures %zu\n", s.parts.size(), s.instances.size(), count[0], count[1], count[2],
           s.indices.size() / 3, (unsigned long long)placed, s.meshes.size(), s.materials.size(), s.textures.size());
    printf("MiB: geometry %.1f, vertex light %.1f, light maps %.1f, material textures %.1f, file %.1f\n", (s.positions.size() * 4 + s.vertices.size() * sizeof(Vertex) + s.indices.size() * 4) / 1048576., s.vertexLight.size() * 4 / 1048576.,
           lightBytes / 1048576., (s.texels.size() - lightBytes) / 1048576., fs::file_size(target) / 1048576.);
    for (auto& [k, n] : why) printf("  %5d  %s\n", n, k.c_str());
    printf("all: %.2f s, largest memory use %.0f MiB\n", since(begin), memory(true));
    return 0;
} catch (const std::exception& e) {
    return printf("%s\n", e.what()), 1;
}

// Windows keeps the file packed on the disk and unpacks it while it is read (as `compact /exe:xpress8k` does). No reader notices; where it does not exist the file stays as it is.
static void squeeze(const fs::path& file) {
    using Set = HRESULT(WINAPI*)(HANDLE, ULONG, void*, ULONG);
    static const auto lib = LoadLibraryExW(L"wofutil.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    static const auto set = lib ? reinterpret_cast<Set>(reinterpret_cast<void*>(GetProcAddress(lib, "WofSetFileDataLocation"))) : nullptr;
    if (!set) return;
    HANDLE f = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    struct { ULONG algorithm, flags; } way{2, 0}; // FILE_PROVIDER_COMPRESSION_XPRESS8K
    auto begin = Clock::now();
    const HRESULT r = set(f, 2, &way, sizeof way); // WOF_PROVIDER_FILE
    FlushFileBuffers(f); // the packed bytes are new ones: on the disk as well before the file takes over the name
    CloseHandle(f);
    ULONG high = 0;
    const ULONG lower = GetCompressedFileSizeW(file.c_str(), &high);
    printf("packed %08lx %.2f s, %.0f MiB on the disk\n", (unsigned long)r, since(begin), (double(high) * 4294967296. + lower) / 1048576.);
}

int wmain(int argc, wchar_t** argv) try {
    std::set_new_handler([] { starved = true; throw std::bad_alloc(); });
    if (argc < 4) return printf("city <CookedPC> <out.city> <map>_p | <level parts...>\ncity <CookedPC> <folder> all [<map>_p to do first]\n"), 1;
    const bool all = !_wcsicmp(argv[3], L"all");
    const bool pack = !all && low(bake::pathText(argv[2])).ends_with(".pack");
    if (all || pack) {
        if (!CreateMutexW(nullptr, FALSE, L"Local\\MirrorsEdgeCityFiles")) return printf("cannot lock city files\n"), 1;
        if (GetLastError() == ERROR_ALREADY_EXISTS) return printf("already running\n"), 4;
    }
    if (!all) {
        if (pack && !mayWritePack(argv[2])) return printf("pack is newer or cannot be checked, keeping it\n"), 3;
        std::vector<std::string> want;
        for (int i = 3; i < argc; ++i) want.push_back(bake::pathText(argv[i]));
        return make(argv[1], argv[2], want, pack);
    }
    SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS); // behind the game; the caller chooses the cores
    std::vector<std::string> maps;
    std::unique_ptr<Library> lib;
    std::error_code ignored;
    try {
        lib = std::make_unique<Library>(argv[1]);
        for (auto& [n, p] : lib->stems) if (isMap(p) && n.ends_with("_p")) maps.push_back(n);
        std::stable_sort(maps.begin(), maps.end(), [](auto& a, auto& b) { return a.starts_with("tt_") < b.starts_with("tt_"); }); // the story first
        if (argc > 4) std::stable_partition(maps.begin(), maps.end(), [&](auto& a) { return a == low(bake::pathText(argv[4])); }); // before it the map the player is in
        if (maps.empty()) return printf("no maps found\n"), 1;
        if (argc > 5 && !_wcsicmp(argv[5], L"current")) {
            if (maps.front() != low(bake::pathText(argv[4]))) return printf("current map not found\n"), 1;
            maps.resize(1);
        }
        // Isolated runs can stop after the first map or two. The normal run still covers every map.
        if (auto limit = getenv("UNBOUND_Harness_CityMaps"); limit && (*limit == '1' || *limit == '2') && !limit[1])
            maps.resize(std::min(maps.size(), size_t(*limit - '0')));
        fs::create_directories(argv[2]);
        for (auto& old : fs::directory_iterator(argv[2]))
            ub::city::RemoveCacheFile(old.path().c_str(), old.path().filename().native(), true);
    } catch (const std::exception& e) { return printf("%s\n", e.what()), 1; }
    Present present(*lib);
    int failed = 0;
    for (size_t i = 0; i < maps.size(); ++i) {
        const auto name = maps[i].substr(0, maps[i].size() - 2);
        const fs::path end = fs::path(argv[2]) / (std::u8string(name.begin(), name.end()) + u8".pack");
        printf("@ %zu of %zu %s\n", i, maps.size(), name.c_str());
        fflush(stdout);
        // this happens at every start of the game, a few reads in each of 600 files: they wait for those of the game
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
        const bool retry = ub::city::NeedsRebuild(end.c_str());
        const bool same = !retry && present.fresh(end);
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
        if (same) continue;
        if (!mayWritePack(end)) {
            printf("%s is newer, unreadable or belongs to another program. Keeping it\n", bake::pathText(end).c_str());
            ++failed;
            continue;
        }
        uint64_t available = fs::space(argv[2], ignored).available;
        if (ignored) return printf("cannot check free disk space\n"), 1;
        // Tests can simulate a shortage. Never overrule an actual shortage.
        if (auto limit = getenv("UNBOUND_Harness_CityFreeMiB")) available = std::min(available, strtoull(limit, nullptr, 10) << 20);
        if (available < (uint64_t(ub::city::kFreeGiB) << 30)) return printf("less than %u GiB free on the disk\n", ub::city::kFreeGiB), 2;
        if (make(argv[1], end, {maps[i]}, true, squeeze)) ++failed;
        else if (retry) ub::city::NeedsRebuild(end.c_str(), true);
    }
    printf("@ %zu of %zu done, %d failed\n", maps.size(), maps.size(), failed);
    return failed ? 3 : 0;
} catch (const std::exception& e) {
    return printf("city preparation failed: %s\n", e.what()), 1;
}
