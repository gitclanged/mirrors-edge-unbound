// The city of one chapter, ready for the ray pass of the renderer: what tools/city writes on the player's PC and city_mirrors.cpp hands over piece by
// piece. Arrays exactly as city_api.h wants them, in the order in which they are read. It holds the game's own data and is never shipped.
#pragma once
#include "city_api.h"
#include "../../tools/city/city_version.h"
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace ub::city {
constexpr char kFileTag[8] = { 'M', 'E', 'C', 'P', 'A', 'C', 'K', 0 };
constexpr uint32_t kFileVersion = UB_CITY_PACK_VERSION;
constexpr uint32_t kBlock = 1u << 20;       // no piece of a level part is larger; a texture may be (FileHead::largest)
constexpr uint32_t kMost = 16u << 20;       // no texture size and no head is larger: the game has few addresses left
constexpr uint32_t kSource = 64;            // bytes of a `Source`

struct FileHead {
    char tag[8];
    uint32_t version, head;                 // bytes of everything before the first texel: tables below, read at once
    uint32_t sum, sourceSum;                // of the head after this number (from `sourceSum` on), of the sources
    uint64_t bytes;                         // of the whole file: a shorter one is damaged
    uint32_t classes, materials, textures, parts;
    uint32_t largest, sources;              // bytes of the largest texture size; entries of `Source` at the very end (tools/city/format.h)
    UbCityEnvironment environment;
};
// After the head: UbCityClass[classes], UbCityMaterial[materials], FileTexture[textures], FilePart[parts], UbCityChunk[...] and a sum (uint32) of each
// texture and of each block of each stream of each part. From the next multiple of 4096 on the texels and the streams, each at a multiple of 16.
struct FileTexture { uint32_t kind, layer, mip, bytes; uint64_t at; };
struct FilePart {
    char name[48];                          // level part without folder and extension, lower case
    uint32_t counts[UbCityStreamCount], top, chunks, firstChunk;
    float lo[3], hi[3];
    uint32_t firstSum;
    uint64_t at[UbCityStreamCount];
};
constexpr uint32_t kStride[UbCityStreamCount] = { sizeof(UbCityNode), sizeof(UbCityTriangle), sizeof(UbCityShade), sizeof(UbCityPlane), sizeof(UbCityGlassVertex), 4, 12, 4 };
static_assert(sizeof(FileTexture) == 24 && sizeof(FilePart) == 184 && sizeof(UbCityChunk) == 36 && sizeof(FileHead) == 200);

constexpr uint64_t Aligned(uint64_t at, uint64_t to) { return (at + to - 1) & ~(to - 1); }
constexpr uint32_t PerBlock(uint32_t stream) { return kBlock / kStride[stream]; }
constexpr uint32_t Blocks(uint32_t stream, uint32_t count) { return uint32_t((uint64_t(count) + PerBlock(stream) - 1) / PerBlock(stream)); }
constexpr uint64_t MipBytes(uint32_t format, uint64_t w, uint64_t h) {
    if (format == UbCityBC1 || format == UbCityBC3 || format == UbCityBC7) return ((w + 3) / 4) * ((h + 3) / 4) * (format == UbCityBC1 ? 8 : 16);
    return w * h * (format == UbCityRGBA16F ? 8 : format == UbCityR8 ? 1 : 4);
}
// Against damage, not against malice. Every step can be undone, so a single changed word always gives another sum.
inline uint32_t Sum(const void* data, size_t bytes) {
    constexpr uint32_t odd = 2654435761u;
    auto p = (const char*)data;
    uint32_t a = 1, b = 2, c = 3, d = 4, w[4];
    auto step = [&] { a = _rotl(a ^ w[0], 13) * odd; b = _rotl(b ^ w[1], 13) * odd; c = _rotl(c ^ w[2], 13) * odd; d = _rotl(d ^ w[3], 13) * odd; };
    for (size_t n = bytes / 16; n--; p += 16) memcpy(w, p, 16), step();
    memset(w, 0, sizeof w);
    memcpy(w, p, bytes % 16);
    step();
    uint32_t r = uint32_t(bytes);
    for (uint32_t v : { a, b, c, d }) r = _rotl(r ^ v, 11) * odd;
    return r ^ r >> 15;
}
inline uint32_t HeadSum(const char* head, uint32_t bytes) { return Sum(head + offsetof(FileHead, sourceSum), bytes - offsetof(FileHead, sourceSum)); }

// What is wrong with the first bytes of a file of this size? Null: `head` can be read, and then looked at with Tables.
inline const char* Wrong(const FileHead& h, uint64_t size) {
    if (memcmp(h.tag, kFileTag, sizeof h.tag)) return "is damaged";
    if (h.version != kFileVersion) return "is of another version";
    if (h.bytes != size) return "is cut off";
    return h.head < sizeof h || h.head > kMost || h.head > size || size > 1ull << 32 ? "is damaged" : nullptr;
}

// The tables of a file. Nothing in them is used before Look has seen all of it: every number stays within what it counts in, and everything lies
// exactly where the tool puts it, so nothing overlaps and nothing is missing. The same for what is read later, piece by piece.
struct Tables {
    const FileHead* h = nullptr;
    const UbCityClass* classes = nullptr;
    const UbCityMaterial* materials = nullptr;
    const FileTexture* textures = nullptr;
    const FilePart* parts = nullptr;
    const UbCityChunk* chunks = nullptr;
    const uint32_t* sums = nullptr;
    uint32_t masks = 0;                     // layers of the texture that holds the masks

    bool Look(const char* head) {           // head: FileHead::head bytes, for which Wrong has said nothing
        h = (const FileHead*)head;
        if (h->sum != HeadSum(head, h->head)) return false;
        uint64_t end = sizeof *h + uint64_t(h->classes) * sizeof *classes + uint64_t(h->materials) * sizeof *materials + uint64_t(h->textures) * sizeof *textures + uint64_t(h->parts) * sizeof *parts;
        if (end > h->head || h->classes > UbCityMaxClasses || !h->materials || h->materials > 65536) return false;
        classes = (const UbCityClass*)(h + 1);
        materials = (const UbCityMaterial*)(classes + h->classes);
        textures = (const FileTexture*)(materials + h->materials);
        parts = (const FilePart*)(textures + h->textures);
        chunks = (const UbCityChunk*)(parts + h->parts);
        uint64_t boxes = 0, blocks = h->textures;
        for (uint32_t i = 0; i < h->parts; ++i) {
            boxes += parts[i].chunks;
            for (uint32_t k = 0; k < UbCityStreamCount; ++k) blocks += Blocks(k, parts[i].counts[k]);
        }
        if (end + boxes * sizeof *chunks + blocks * sizeof *sums != h->head) return false;
        sums = (const uint32_t*)(chunks + boxes);

        masks = 0;
        for (uint32_t i = 0; i < h->classes; ++i) {
            auto& c = classes[i];
            if (!c.width || !c.height || c.width > 4096 || c.height > 4096 || !c.mips || c.mips > 13 || !(std::max(c.width, c.height) >> (c.mips - 1))) return false;
            if (!c.layers || c.layers > UbCityMaxLayers || !c.format || c.format > UbCityR8 || (c.format == UbCityR8 && masks)) return false;
            if (c.format == UbCityR8) masks = c.layers;
        }
        uint64_t at = Aligned(h->head, 4096);
        uint32_t layers[UbCityMaxClasses]{}, largest = 0;
        for (uint32_t i = 0; i < h->textures;) {                            // layer after layer, each from the largest size to the smallest
            const uint32_t kind = textures[i].kind;
            if (kind >= h->classes || classes[kind].mips > h->textures - i) return false;
            auto& c = classes[kind];
            for (uint32_t mip = 0; mip < c.mips; ++mip, ++i) {
                auto& t = textures[i];
                if (t.kind != kind || t.layer != layers[kind] || t.mip != mip || t.at != at || t.bytes > kMost) return false;
                if (t.bytes != MipBytes(c.format, std::max(1u, c.width >> mip), std::max(1u, c.height >> mip))) return false;
                largest = std::max(largest, t.bytes);
                at = Aligned(at + t.bytes, 16);
            }
            ++layers[kind];
        }
        for (uint32_t i = 0; i < h->classes; ++i) if (layers[i] != classes[i].layers) return false;
        if (h->largest != largest || !Picture(h->environment.skyTexture) || !Picture(h->environment.cubeTexture)) return false;
        for (uint32_t i = 0; i < h->materials; ++i) {
            auto& m = materials[i];
            if (!Picture(m.textures & 0xffff) || !Picture(m.textures >> 16) || (m.mirror & 1u << 16 && !Picture(m.mirror & 0xffff))) return false;
        }

        uint64_t box = 0, sum = h->textures, nodes = 0, triangles = 0, planes = 0;
        for (uint32_t i = 0; i < h->parts; ++i) {
            auto& p = parts[i];
            if (!p.name[0] || !memchr(p.name, 0, sizeof p.name) || !p.top || p.top > p.counts[UbCityNodes]) return false;
            if (p.counts[UbCityShades] != p.counts[UbCityTriangles] || p.firstChunk != box || p.firstSum != sum) return false;
            for (uint32_t k = 0; k < UbCityStreamCount; ++k) {
                if (p.at[k] != at) return false;
                at = Aligned(at + uint64_t(p.counts[k]) * kStride[k], 16);
                sum += Blocks(k, p.counts[k]);
            }
            for (uint32_t n = 0; n < p.chunks; ++n, ++box) {
                auto& c = chunks[box];
                const uint32_t most = p.counts[c.glass ? UbCityGlassIndices : UbCitySolidIndices];
                if (c.glass > 1 || c.firstIndex > most || c.indexCount > most - c.firstIndex) return false;
            }
            planes += p.counts[UbCityPlanes];
            nodes += p.counts[UbCityNodes];
            triangles += p.counts[UbCityTriangles];
        }
        return planes <= UbCityPlaneLimit && nodes < UbCityPlaceMask && triangles < UbCityPlaceMask && at + uint64_t(h->sources) * kSource == h->bytes;
    }
    bool Picture(uint32_t place) const {    // of a material: a layer that is there, or none
        const uint32_t kind = place >> 10;
        return place == UbCityNoTexture || (kind < h->classes && (place & 1023) < classes[kind].layers && classes[kind].format != UbCityR8);
    }

    // Is a piece what the tool has written? first: a multiple of PerBlock, count: up to the end of the block or of the stream.
    bool Same(uint32_t texture, const void* data) const { return Sum(data, textures[texture].bytes) == sums[texture]; }
    bool Same(const FilePart& p, uint32_t stream, uint32_t first, uint32_t count, const void* data) const {
        uint32_t i = p.firstSum + first / PerBlock(stream);
        for (uint32_t k = 0; k < stream; ++k) i += Blocks(k, p.counts[k]);
        return Sum(data, size_t(count) * kStride[stream]) == sums[i];
    }
    // Does every number in it point to something that is there? The card does not ask, and a tree that leads in a circle never ends.
    bool Inside(const FilePart& p, uint32_t stream, uint32_t first, uint32_t count, const void* data) const {
        uint32_t bad = 0;
        auto below = [&](uint32_t n) { for (uint32_t i = 0; i < count; ++i) bad |= ((const uint32_t*)data)[i] >= n; };
        if (stream == UbCityNodes) for (uint32_t i = 0; i < count; ++i) {
            auto& n = ((const UbCityNode*)data)[i];
            for (int k = 0; k < 4; ++k) {
                if (n.lo[0][k] > n.hi[0][k]) continue;                      // no such child. A box that is no number is one
                const uint32_t place = n.child[k] & UbCityPlaceMask, leaves = n.child[k] >> UbCityPlaceBits;
                bad |= !(n.lo[0][k] <= n.hi[0][k]) || (leaves ? place + leaves > p.counts[UbCityTriangles] : place <= first + i || place >= p.counts[UbCityNodes]);
            }
        }
        else if (stream == UbCityShades) for (uint32_t i = 0; i < count; ++i) {
            const uint32_t m = ((const UbCityShade*)data)[i].material;
            bad |= (m & 0xffff) >= h->materials || !Picture(m >> 16);
        }
        else if (stream == UbCityGlassVertices) for (uint32_t i = 0; i < count; ++i) {
            auto& v = ((const UbCityGlassVertex*)data)[i];
            const uint32_t layer = v.mask & UbCityNoMask;
            bad |= v.plane >= p.counts[UbCityPlanes] || (v.mask & ~(UbCityWindow | UbCityPaint | UbCityBoost | UbCityFine | UbCityNoMask)) ||
                   (layer != UbCityNoMask && layer >= masks) || ((v.mask & (UbCityPaint | UbCityBoost)) && !(v.mask & UbCityWindow)) ||
                   ((v.mask & UbCityPaint) && layer == UbCityNoMask) ||
                   ((v.mask & UbCityFine) && (!(v.mask & (UbCityPaint | UbCityBoost)) ||
                        layer + 64 + ((v.mask & UbCityBoost) ? 1 : 0) > masks)) ||
                   ((v.mask & UbCityBoost) && ((v.mask & UbCityPaint) || layer + 1 >= masks));
        }
        else if (stream == UbCityGlassIndices) below(p.counts[UbCityGlassVertices]);
        else if (stream == UbCitySolidIndices) below(p.counts[UbCitySolidVertices]);
        return !bad;
    }
};
} // namespace ub::city
