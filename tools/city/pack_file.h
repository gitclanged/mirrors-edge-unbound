// Writes the file the game reads (src/render/city_file.h) out of a finished scene.
#pragma once
#include "../../src/render/city_file.h"
#include "output.h"
#include "pack.h"
#include "work.h"

namespace city {
// Check both versions, even in explicit single-map mode and when a
// damaged-pack request would otherwise force a rebuild. Never guess
// the layout of the source table in a newer file format.
inline bool mayWritePack(const std::filesystem::path& path) {
    using namespace ub::city;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    FileHead h{};
    DWORD n = 0;
    bool ok = ReadFile(f, &h, sizeof h, &n, nullptr) && n >= offsetof(FileHead, head) &&
              !memcmp(h.tag, kFileTag, sizeof h.tag) && h.version <= kFileVersion;
    if (ok && h.version == kFileVersion && n == sizeof h && h.sources) {
        LARGE_INTEGER size{};
        ok = GetFileSizeEx(f, &size) != FALSE;
        const LONGLONG bytes = LONGLONG(h.sources) * sizeof(Source);
        if (ok && size.QuadPart >= LONGLONG(sizeof h) + bytes) {
            Source first{};
            size.QuadPart -= bytes;
            ok = SetFilePointerEx(f, size, nullptr, FILE_BEGIN) && ReadFile(f, &first, sizeof first, &n, nullptr) &&
                 n == sizeof first && (memcmp(first.name,"tool",5) || first.size <= revision);
        }
    }
    CloseHandle(f);
    return ok;
}
inline bool savePack(Scene& s, const std::filesystem::path& path, void (*last)(const std::filesystem::path&) = nullptr) {
    using namespace ub::city;
    static_assert(sizeof(Source) == kSource);
    const auto textures = packTextures(s);
    if (textures.classes.size() > UbCityMaxClasses) return printf("too many sizes of textures: %zu\n", textures.classes.size()), false;
    const auto materials = packMaterials(s, textures);
    std::vector<PackedPart> parts(s.parts.size());
    parallel(parts.size(), [&](size_t i) { parts[i] = packPart(s, textures, uint32_t(i)); });

    FileHead h{};
    memcpy(h.tag, kFileTag, 8);
    h.version = kFileVersion;
    h.classes = uint32_t(textures.classes.size());
    h.materials = uint32_t(materials.size());
    h.sources = uint32_t(s.sources.size());
    const auto& e = s.environment.at(0);
    auto& env = h.environment;
    memcpy(env.hazeSun, e.hazeSun, 12);
    memcpy(env.hazeColour, e.hazeColour, 12);
    env.hazeAngleStart = e.hazeAngleStart, env.hazeAngleClamp = e.hazeAngleClamp, env.hazeAngleCurve = e.hazeAngleCurve;
    env.hazeDivider = e.hazeDivider, env.hazeDistanceCurve = e.hazeDistanceCurve, env.hazeMultiplier = e.hazeMultiplier;
    env.hazeLow = e.hazeLow, env.hazeNear = e.hazeNear, env.hazeFar = e.hazeFar, env.hazeFarDistance = e.hazeFarDistance;
    memcpy(env.cubeScale, e.cubeScale, 12);
    memcpy(env.skyScale, e.skyScale, 12);
    env.skyTexture = placeOf(textures, e.skyTexture);
    env.cubeTexture = placeOf(textures, e.cubeTexture);
    const float low[3] = {0.75f, 0.85f, 0.95f}, high[3] = {0.25f, 0.5f, 0.85f}; // only without a sky picture
    memcpy(env.skyLow, low, 12);
    memcpy(env.skyHigh, high, 12);

    std::vector<FileTexture> list;
    std::vector<const uint8_t*> data;
    uint64_t at = 0; // from the first texel
    auto add = [&](uint32_t kind, uint32_t layer, uint32_t mip, uint32_t bytes, const uint8_t* from) {
        list.push_back({kind, layer, mip, bytes, at});
        data.push_back(from);
        at += (bytes + 15) & ~15u;
        h.largest = std::max(h.largest, bytes);
    };
    for (size_t i = 0; i < s.textures.size(); ++i) {
        auto& x = s.textures[i];
        const uint8_t* p = &s.texels[x.offset];
        for (uint32_t m = 0; m < x.mips; ++m) {
            const uint32_t n = uint32_t(MipBytes(textures.classes[textures.place[i].kind].format, std::max(1u, x.w >> m), std::max(1u, x.h >> m)));
            add(textures.place[i].kind, textures.place[i].layer, m, n, p);
            p += n;
        }
    }
    if (textures.masks != none) for (uint32_t i = 0; i < textures.classes[textures.masks].layers; ++i) {
        const uint8_t* p = &s.paneTexels[size_t(i) * Pane::bytes];
        for (uint32_t m = 0; m < Pane::mips; ++m) { const uint32_t w = Pane::size >> m; add(textures.masks, i, m, w * w, p); p += w * w; }
    }
    h.textures = uint32_t(list.size());

    std::vector<FilePart> table;
    std::vector<UbCityChunk> chunks;
    std::vector<std::array<const void*, UbCityStreamCount>> streams;
    std::vector<uint32_t> sums(list.size());
    parallel(list.size(), [&](size_t i) { sums[i] = Sum(data[i], list[i].bytes); });
    for (size_t i = 0; i < parts.size(); ++i) {
        auto& p = parts[i];
        if (p.nodes.empty()) continue; // sounds, scripts: nothing to see
        FilePart o{};
        memcpy(o.name, s.parts[i].name, sizeof o.name);
        const size_t n[] = {p.nodes.size(), p.triangles.size(), p.shades.size(), p.planes.size(), p.glassVertices.size(), p.glassIndices.size(), p.solidVertices.size() / 3, p.solidIndices.size()};
        for (int k = 0; k < UbCityStreamCount; ++k) {
            o.counts[k] = uint32_t(n[k]);
            o.at[k] = at;
            at = (at + uint64_t(n[k]) * kStride[k] + 15) & ~15ull;
        }
        o.top = p.top;
        o.chunks = uint32_t(p.chunks.size());
        o.firstChunk = uint32_t(chunks.size());
        chunks.insert(chunks.end(), p.chunks.begin(), p.chunks.end());
        memcpy(o.lo, p.lo, 12);
        memcpy(o.hi, p.hi, 12);
        o.firstSum = uint32_t(sums.size());
        table.push_back(o);
        streams.push_back({p.nodes.data(), p.triangles.data(), p.shades.data(), p.planes.data(), p.glassVertices.data(), p.glassIndices.data(), p.solidVertices.data(), p.solidIndices.data()});
        for (uint32_t k = 0; k < UbCityStreamCount; ++k) for (uint32_t from = 0; from < o.counts[k]; from += PerBlock(k))
            sums.push_back(Sum(static_cast<const char*>(streams.back()[k]) + size_t(from) * kStride[k], size_t(std::min(PerBlock(k), o.counts[k] - from)) * kStride[k]));
    }
    h.parts = uint32_t(table.size());
    const uint64_t tables = sizeof h + textures.classes.size() * sizeof(UbCityClass) + materials.size() * sizeof(UbCityMaterial) + list.size() * sizeof(FileTexture) + table.size() * sizeof(FilePart) + chunks.size() * sizeof(UbCityChunk) + sums.size() * sizeof(uint32_t);
    const uint64_t start = Aligned(tables, 4096);
    h.head = uint32_t(tables);
    for (auto& t : list) t.at += start;
    for (auto& p : table) for (auto& a : p.at) a += start;
    h.bytes = start + at + s.sources.size() * sizeof(Source);
    h.sourceSum = Sum(s.sources.data(), s.sources.size() * sizeof(Source));

    std::vector<char> head(sizeof h);
    auto append = [&](auto& v) { auto p = reinterpret_cast<const char*>(v.data()); head.insert(head.end(), p, p + v.size() * sizeof v[0]); };
    memcpy(head.data(), &h, sizeof h);
    append(textures.classes), append(materials), append(list), append(table), append(chunks), append(sums);
    reinterpret_cast<FileHead*>(head.data())->sum = HeadSum(head.data(), uint32_t(head.size()));
    // never leave behind what the game would refuse
    Tables all;
    bool right = !Wrong(h, h.bytes) && all.Look(head.data());
    for (size_t i = 0; right && i < table.size(); ++i) for (uint32_t k = 0; k < UbCityStreamCount; ++k) right = right && all.Inside(table[i], k, 0, table[i].counts[k], streams[i][k]);
    if (!right) return printf("this scene does not fit the file\n"), false;

    Output out(path);
    out.put(head.data(), head.size());
    for (size_t i = 0; i < list.size(); ++i) out.fill(list[i].at), out.put(data[i], list[i].bytes);
    for (size_t i = 0; i < table.size(); ++i) for (int k = 0; k < UbCityStreamCount; ++k) out.fill(table[i].at[k]), out.put(streams[i][k], size_t(table[i].counts[k]) * kStride[k]);
    out.fill(start + at);
    out.put(s.sources.data(), s.sources.size() * sizeof(Source));
    printf("pack: %u parts, %.1f MiB, of it textures %.1f\n", h.parts, h.bytes / 1048576., (table.empty() ? at : table[0].at[0] - start) / 1048576.);
    for (auto& p : table) printf("  %-32s %8u triangles %6.1f MiB\n", p.name, p.counts[UbCityTriangles], (p.at[UbCityStreamCount - 1] + p.counts[UbCityStreamCount - 1] * 4ull - p.at[0]) / 1048576.);
    return out.finish(last, mayWritePack);
}
} // namespace city
