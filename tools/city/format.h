// The prepared city of one chapter: what tools/city writes and the ray pass of the renderer reads. Layout and meaning: FORMAT.md.
// Made out of the installed game on the player's PC. Such a file holds the game's own data and is never shipped.
#pragma once
#include "output.h"
#include "city_version.h"
#include <cstring>
#include <memory>
#include <vector>

namespace city {
constexpr uint32_t none = ~0u;
constexpr uint32_t version = 5;

enum MaterialFlag : uint32_t {
    Glass = 1,       // shows the reflection: the same as Pane::kind != Nothing. Decided by the formula, see glass.h
    SeeThrough = 2,  // translucent or additive: leave out of the tree
    ReadsCube = 4,   // any material that reads a cube
    Building = 8,    // package B_*
    CutOut = 16,     // alpha 0 in the colour texture is a hole
    Sky = 32,        // sky dome, clouds: leave out of the tree, use Environment::skyTexture
    Glowing = 64,    // has a glow texture or glow colour
    Unlit = 128,     // light is ignored
    TwoSided = 256,
    Billboard = 512, // holds writing or a picture, texture may be larger than 512
    Moving = 1024,   // formula contains time, a camera term or a script colour; a still value was put in
    Doubtful = 2048, // formula was not understood completely
};

struct Part {
    char name[48]; // level part without folder and extension, lower case
    uint32_t firstInstance, instances;
    uint32_t firstLight, lights; // bytes of LightTexels that belong to this part alone
    float lo[3], hi[3];
};
struct Vertex {
    float u, v;      // for the colour and glow textures (repeat), before Material::uv
    uint16_t lu, lv; // for the light map: 0..65535 = 0..1, then Instance::lightUV
};
struct Mesh {
    uint32_t firstVertex, vertices, firstSection, sections;
    float lo[3], hi[3];
};
struct Section {
    uint32_t firstIndex, triangles;
    float density;      // log2(texture coordinate units per mesh unit), before Material::uv
    float lightDensity; // the same for the light map coordinates 0..1, before Instance::lightUV
};
struct Instance {
    float place[12]; // 3 rows of 4: world = place * (mesh position, 1)
    uint32_t mesh, firstMaterial, part;
    uint32_t lightTexture; // number in textures, or none
    uint32_t firstLight;   // number in vertexLight of the mesh's first vertex, or none
    float lightUV[4];      // light map place = lu,lv * xy + zw
    float light[3];        // factor for the light texture. With neither texture nor vertex light: the light itself
};
struct Material {
    uint32_t colour, glow;  // number in textures, or none
    uint32_t flags;
    float uv[2], uvAdd[2];  // texture place = u,v * uv + uvAdd
    float uvDensity;        // log2 of the mean of uv, add to Section::density
    float tint[3];          // factor for the colour texture (or the colour itself when there is none)
    float glowTint[3];      // factor for the glow texture (or the glow itself; 0 = no glow)
    float mean[3];          // mean colour after tint, for far hits and tests
    uint32_t name;          // offset in names
};
struct Texture {
    uint32_t w, h, mips;
    uint32_t kind;   // 1 BC1 sRGB, 2 BC1 sRGB with holes (alpha 0 or 1), 3 E5B9G9R9 float (sky), 4 BC7 sRGB (light maps)
    uint32_t offset, bytes; // in texels; mips one after the other from the largest
};
// What a glass house takes from the chapter's cube, one per material; texture and tint both empty = nothing.
// The colour in Material holds it already for a still view (mean of the cube, 45 degrees), this changes it with the view.
struct Mirror {
    uint32_t texture;  // BC1 sRGB, same coordinates as Material::colour; none = tint alone
    float tint[3];     // 0 = this material does not reflect
    float facing, edge, power; // strength = facing + (edge - facing) * (1 - |cos|)^power
    float bright;      // answer to a cube value c = c * (1 - bright) + c^6 * bright
    float rest[3];     // answer to the mean of the cube, already in the colour
    uint32_t glow;     // 1: belongs to the glow, 0: to the colour that is multiplied by the light
};
// Where on a material a reflection can be seen at all (chunks PANE, PANT), one per material.
struct Pane {
    enum Kind : uint32_t { Nothing, Masked, Everywhere };
    static constexpr uint32_t size = 256, mips = 9, bytes = (size*size*4-1)/3; // 256 through 1
    // Only the city panorama needs a finer grid. Each tile includes
    // its neighbours so filtering crosses a tile seam continuously.
    static constexpr int tiles = 8, border = 16, inner = size - 2*border, fine = tiles*inner;
    static constexpr int cubeLod = 2; // keep the original 64-cell guard on cube masks, also in D3D9CityPass
    static_assert((size >> cubeLod) == 64);
    uint32_t kind;     // Nothing: no ray for this material. Masked: a mask of size x size texels. Everywhere: a ray for every pixel
    uint32_t layer;    // number of the mask, counted over the masked materials: its texels start at layer * bytes
    float blur;        // half angle of the highlight in radians (0 = mirror)
    float strength;    // greatest change of the picture (0..1 of the screen's range) between a dark and a bright reflection
    enum Flag : uint32_t { Window = 1, Painted = 2, Boost = 4, Fine = 8 };
    uint32_t flags;    // Painted uses area at layer. Boost uses area at layer+1 after the cube mask.
    uint32_t reserved[3];
};
static_assert(sizeof(Pane) == 32);
// A file of the game this scene was made from (chunk FROM). When one of them is not the same any more, the scene is out of date.
struct Source {
    char name[40];     // path below CookedPC, or "?name" for a package that was wanted and missing; the first entry is the tool itself: name "tool", size = its revision
    uint64_t hash;     // of its head and three more places
    uint64_t size;
    int64_t time;      // last change as Windows keeps it (FILETIME)
};
static_assert(sizeof(Source) == 64);
constexpr uint64_t revision = UB_CITY_REVISION; // of the tool: raise it when the same game files give another scene
struct Environment {
    float sunDirection[3]; // towards the sun
    float sunColour[3];
    uint32_t cubeTexture;  // the chapter's cube as a picture of all directions (kind 3), read with the vector Mirror describes; none = no cube
    float unused[7];
    uint32_t skyTexture; // number in textures or none
    float skyScale[3];
    float cubeScale[3];  // scene light (this file) * cubeScale = value as the chapter's own cube holds it
    // the game's sun haze, added to every picture point by its distance and its direction to the sun
    float hazeSun[3]; // place of the sun
    float hazeColour[3];
    float hazeAngleStart, hazeAngleClamp, hazeAngleCurve;
    float hazeDivider, hazeDistanceCurve;
    float hazeMultiplier, hazeLow, hazeNear, hazeFar, hazeFarDistance;
};

struct Scene {
    std::vector<Part> parts;
    std::vector<float> positions; // 3 per vertex, mesh space
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices; // 3 per triangle, relative to Mesh::firstVertex
    std::vector<Mesh> meshes;
    std::vector<Section> sections;
    std::vector<Instance> instances;
    std::vector<uint32_t> instanceMaterials;
    std::vector<Material> materials;
    std::vector<Mirror> mirrors; // one per material
    std::vector<Texture> textures;
    std::vector<uint8_t> texels;
    std::vector<uint32_t> vertexLight; // R9G9B9E5 linear light per vertex of an instance
    std::vector<Environment> environment; // one
    std::vector<float> points;            // 3 per player start or checkpoint
    std::vector<char> names;              // zero ended
    std::vector<Pane> panes;              // one per material; may be missing
    std::vector<uint8_t> paneTexels;      // may be missing
    std::vector<Source> sources;          // may be missing

    template <class Fn> bool each(Fn f) {
        return f("PART", parts) && f("POSN", positions) && f("VERT", vertices) && f("INDX", indices) &&
               f("MESH", meshes) && f("SECT", sections) && f("INST", instances) && f("IMAT", instanceMaterials) &&
               f("MATL", materials) && f("MIRR", mirrors) && f("TEXT", textures) && f("TEXL", texels) && f("VLIT", vertexLight) &&
               f("ENVR", environment) && f("PONT", points) && f("NAME", names) && f("PANE", panes) && f("PANT", paneTexels) && f("FROM", sources);
    }
    struct Chunk {
        char tag[4];
        uint32_t stride;
        uint64_t offset, count;
    };
    // Does every number point to something that is there? Nobody reads a scene before this has said so.
    bool sound() const {
        auto in = [](uint64_t first, uint64_t n, size_t of) { return first + n <= of; };
        auto ends = [](const auto& text) { return memchr(text, 0, sizeof text) != nullptr; };
        auto picture = [&](uint32_t t, bool sky = false) { return t == none || (t < textures.size() && (textures[t].kind == 3) == sky); };
        for (auto& t : textures) {
            if (!t.w || !t.h || t.w > 4096 || t.h > 4096 || !t.mips || t.mips > 13 || !(std::max(t.w, t.h) >> (t.mips - 1)) || !t.kind || t.kind > 4 || !in(t.offset, t.bytes, texels.size())) return false;
            uint64_t bytes = 0;
            for (uint32_t k = 0; k < t.mips; ++k) {
                const uint64_t w = std::max(t.w >> k, 1u), h = std::max(t.h >> k, 1u);
                bytes += t.kind == 3 ? w * h * 4 : ((w + 3) / 4) * ((h + 3) / 4) * (t.kind == 4 ? 16 : 8);
            }
            if (bytes != t.bytes) return false;
        }
        if (positions.size() != 3 * vertices.size() || points.size() % 3 || materials.empty() || mirrors.size() != materials.size() || environment.size() != 1) return false;
        if (!picture(environment[0].skyTexture, true) || !picture(environment[0].cubeTexture, true) || (!names.empty() && names.back())) return false;
        for (auto& p : parts) if (!ends(p.name) || !in(p.firstInstance, p.instances, instances.size()) || !in(p.firstLight, p.lights, texels.size())) return false;
        uint64_t section = 0, index = 0; // they lie one after the other
        for (auto& m : meshes) {
            if (!in(m.firstVertex, m.vertices, vertices.size()) || !in(m.firstSection, m.sections, sections.size()) || m.firstSection < section) return false;
            section = uint64_t(m.firstSection) + m.sections;
            for (uint32_t k = 0; k < m.sections; ++k) {
                auto& c = sections[m.firstSection + k];
                if (!in(c.firstIndex, 3ull * c.triangles, indices.size()) || c.firstIndex < index) return false;
                index = c.firstIndex + 3ull * c.triangles;
                for (uint64_t i = c.firstIndex; i < index; ++i) if (indices[size_t(i)] >= m.vertices) return false;
            }
        }
        for (auto& o : instances) {
            if (o.mesh >= meshes.size() || o.part >= parts.size() || !picture(o.lightTexture) || !in(o.firstMaterial, meshes[o.mesh].sections, instanceMaterials.size())) return false;
            if (o.firstLight != none && !in(o.firstLight, meshes[o.mesh].vertices, vertexLight.size())) return false;
        }
        for (uint32_t m : instanceMaterials) if (m >= materials.size()) return false;
        for (auto& m : materials) if (!picture(m.colour) || !picture(m.glow) || m.name >= names.size()) return false;
        for (auto& m : mirrors) if (!picture(m.texture)) return false;
        if ((!panes.empty() && panes.size() != materials.size()) || paneTexels.size() % Pane::bytes) return false;
        for (auto& p : panes) {
            if (p.kind > Pane::Everywhere || (p.kind == Pane::Masked && p.layer >= paneTexels.size() / Pane::bytes)) return false;
            if (p.flags & ~(Pane::Window | Pane::Painted | Pane::Boost | Pane::Fine)) return false;
            if ((p.flags & (Pane::Painted | Pane::Boost)) && (p.kind != Pane::Masked || !(p.flags & Pane::Window))) return false;
            if ((p.flags & Pane::Fine) && (!(p.flags & (Pane::Painted | Pane::Boost)) ||
                p.layer + Pane::tiles*Pane::tiles + ((p.flags & Pane::Boost) ? 1 : 0) > paneTexels.size()/Pane::bytes)) return false;
            if ((p.flags & Pane::Boost) && ((p.flags & Pane::Painted) || p.layer + 1 >= paneTexels.size() / Pane::bytes)) return false;
        }
        for (auto& q : sources) if (!ends(q.name)) return false;
        return true;
    }
    bool save(const std::filesystem::path& path) {
        std::vector<Chunk> dir;
        uint64_t at = 16 + 32 * sizeof(Chunk);
        each([&](const char* tag, auto& v) {
            Chunk c{{}, uint32_t(sizeof v[0]), at, v.size()};
            memcpy(c.tag, tag, 4);
            dir.push_back(c);
            at = (at + c.count * c.stride + 255) & ~255ull;
            return true;
        });
        const char head[8] = {'M', 'E', 'C', 'I', 'T', 'Y', 0, 0};
        const uint32_t v[2] = {version, uint32_t(dir.size())};
        Output out(path);
        out.put(head, 8), out.put(v, 8), out.put(dir.data(), dir.size() * sizeof(Chunk));
        size_t i = 0;
        each([&](const char*, auto& a) {
            out.fill(dir[i++].offset); // also for an empty one, whose place must lie in the file
            out.put(a.data(), a.size() * sizeof a[0]);
            return true;
        });
        return out.finish();
    }
    // False: the file is no good, and this scene is as it was.
    bool load(const std::filesystem::path& path) try {
        FILE* open = nullptr;
        if (_wfopen_s(&open, path.c_str(), L"rb") || !open) return false;
        const std::unique_ptr<FILE, int (*)(FILE*)> f(open, fclose);
        char head[8];
        uint32_t v[2]{};
        if (fread(head, 8, 1, open) != 1 || memcmp(head, "MECITY\0", 8) || fread(v, 8, 1, open) != 1 || v[0] != version || v[1] > 32) return false;
        std::vector<Chunk> dir(v[1]);
        if (fread(dir.data(), sizeof(Chunk), dir.size(), open) != dir.size() || _fseeki64(open, 0, SEEK_END)) return false;
        const int64_t end = _ftelli64(open);
        if (end < 0) return false;
        const uint64_t size = uint64_t(end);
        uint64_t left = size; // all of them together are no larger than the file
        Scene s;
        const bool ok = s.each([&](const char* tag, auto& a) {
            for (auto& c : dir)
                if (!memcmp(c.tag, tag, 4)) {
                    if (c.stride != sizeof a[0] || c.offset > size || c.count > std::min(size - c.offset, left) / c.stride) return false; // cut off or damaged
                    left -= c.count * c.stride;
                    a.resize(size_t(c.count));
                    return !c.count || (!_fseeki64(open, int64_t(c.offset), SEEK_SET) && fread(a.data(), c.stride, size_t(c.count), open) == c.count);
                }
            return !memcmp(tag, "PAN", 3) || !memcmp(tag, "FROM", 4);
        });
        if (!ok || !s.sound()) return false;
        std::swap(*this, s);
        return true;
    } catch (const std::exception&) { return false; } // no memory for it
};
} // namespace city
