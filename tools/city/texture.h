// Textures of the game's packages to linear pictures and back to BC1.
#pragma once
#include "format.h"
#include "level.h"
#include <map>
#include <memory>
#include <mutex>
#include <set>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#undef far
#undef near

namespace city {
namespace fs = std::filesystem;

// A file as memory: only the pages that are read come in, and Windows can drop them again at any time.
struct Mapped {
    Bytes bytes;
    explicit Mapped(const fs::path& path) {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return;
        LARGE_INTEGER n{};
        GetFileSizeEx(f, &n);
        if (HANDLE m = n.QuadPart ? CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr) {
            if (auto* p = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0)) bytes = {static_cast<const uint8_t*>(p), size_t(n.QuadPart)};
            CloseHandle(m);
        }
        CloseHandle(f);
    }
    ~Mapped() { if (bytes.data()) UnmapViewOfFile(bytes.data()); }
    Mapped(const Mapped&) = delete;
    Mapped& operator=(const Mapped&) = delete;
};

inline std::string low(std::string s) { for (char& c : s) c = char(tolower(static_cast<unsigned char>(c))); return s; }
inline uint64_t mix(uint64_t h, const void* data, size_t n) { for (auto p = static_cast<const uint8_t*>(data); n--; ++p) h = (h ^ *p) * 1099511628211ull; return h; }
// A name as `Source` keeps it: a long one is cut off, but no other one becomes the same.
inline std::string brief(const std::string& name) {
    if (name.size() < sizeof Source::name - 1) return name;
    char end[20];
    snprintf(end, sizeof end, "#%016llx", static_cast<unsigned long long>(mix(14695981039346656037ull, name.data(), name.size())));
    return name.substr(0, 20) + end;
}
// What tells a file of the game from another one in its place: size and time, and because these can be copied, a hash of its head and of three more places.
inline Source sourceOf(const fs::path& root, const fs::path& file) {
    Source q{};
    strncpy_s(q.name, brief(low(bake::pathText(file.lexically_relative(root)))).c_str(), _TRUNCATE);
    std::error_code e;
    q.size = fs::file_size(file, e);
    q.time = fs::last_write_time(file, e).time_since_epoch().count();
    std::ifstream f(file, std::ios::binary);
    std::vector<char> block(size_t(std::min<uint64_t>(16384, e ? 0 : q.size)));
    if (block.empty()) return q;
    q.hash = 14695981039346656037ull;
    for (int k = 0; k < 4; ++k) {
        f.seekg(std::streamoff((q.size - block.size()) / 3 * k));
        if (!f.read(block.data(), block.size())) return q.hash = 0, q;
        q.hash = mix(q.hash, block.data(), block.size());
    }
    return q;
}

// Everything under CookedPC by name. Large mips and imported objects live in other files than the map.
struct Library {
    std::map<std::string, fs::path> stems;
    std::map<std::string, std::unique_ptr<bake::Package>> packages;
    std::map<std::string, std::unique_ptr<Mapped>> raw;
    std::set<std::string> missing;   // asked for and not there
    std::map<fs::path, Source> used; // every file that was read, as it was just before
    std::string broken;              // one that is there and cannot be read: what is made without it must not be kept
    fs::path root;
    std::recursive_mutex lock;
    explicit Library(const fs::path& cooked) : root(cooked) {
        for (auto& e : fs::recursive_directory_iterator(cooked)) {
            if (!e.is_regular_file()) continue;
            auto x = low(bake::pathText(e.path().extension())), s = low(bake::pathText(e.path().stem()));
            if (x == ".me1") stems.try_emplace(s, e.path());
            if (x == ".upk" || x == ".u") stems[s] = e.path();
        }
    }
    void bad(const std::string& file) { std::lock_guard g(lock); broken = file; }
    // make(): what is in the file, or nothing. Somebody may hold it just now, a scanner or Steam: it is tried again for a second.
    template <class Make> auto read(const fs::path& path, Make make) {
        decltype(make()) r;
        for (int i = 0; !r && i < 6; ++i) try {
            if (i) Sleep(200);
            auto q = sourceOf(root, path);
            if (!q.hash) continue;
            r = make();
            std::lock_guard g(lock);
            used[path] = q;
        } catch (const std::exception&) {}
        if (!r) bad(bake::pathText(path));
        return r;
    }
    std::unique_ptr<Package> open(const fs::path& path) { return read(path, [&] { return std::make_unique<Package>(path); }); }
    const Mapped* file(const std::string& stem) {
        std::lock_guard g(lock);
        auto f = stems.find(stem);
        if (f == stems.end()) return missing.insert(stem), nullptr;
        auto [slot, fresh] = raw.try_emplace(stem);
        if (fresh) slot->second = read(f->second, [&] { auto m = std::make_unique<Mapped>(f->second); return m->bytes.empty() ? nullptr : std::move(m); });
        return slot->second.get();
    }
    const Package* package(const std::string& stem) {
        std::lock_guard g(lock);
        auto f = stems.find(stem);
        if (f == stems.end()) return missing.insert(stem), nullptr;
        auto [slot, fresh] = packages.try_emplace(stem);
        if (fresh) slot->second = open(f->second);
        return slot->second.get();
    }
    // follow an import into its own package
    std::pair<const Package*, int> resolve(const Package& p, int id) {
        if (id >= 0) return {&p, id};
        auto full = p.path(id);
        auto dot = full.find('.');
        auto* q = dot == std::string::npos ? nullptr : package(full.substr(0, dot));
        if (!q) return {nullptr, 0};
        auto rest = full.substr(dot + 1);
        for (int k = 1; k < int(q->objects.size()); ++k)
            if (q->objects[k].name.size() <= rest.size() && (q->path(k) == rest || q->path(k) == full)) return {q, k};
        return {nullptr, 0};
    }
};

struct Pixel { uint8_t r, g, b, a; };
struct Picture {
    int w = 0, h = 0;
    std::vector<Pixel> p;
};
struct TextureInfo {
    int w = 0, h = 0;
    bool srgb = true, clampX = false, clampY = false;
    float unpackMin[4] = {0, 0, 0, 0}, unpackMax[4] = {1, 1, 1, 1};
    std::string format;
    std::vector<Picture> mips; // from the first one within the limit
    std::string error;
};

inline Pixel wide(unsigned v) {
    unsigned r = v >> 11, g = v >> 5 & 63, b = v & 31;
    return {uint8_t(r << 3 | r >> 2), uint8_t(g << 2 | g >> 4), uint8_t(b << 3 | b >> 2), 255};
}
inline void decodeColour(const uint8_t* b, Pixel out[16], bool holes) {
    unsigned u = b[0] | b[1] << 8, v = b[2] | b[3] << 8;
    Pixel c[4] = {wide(u), wide(v)};
    auto mix = [&](int s, int t, int n) { return Pixel{uint8_t((c[0].r * s + c[1].r * t) / n), uint8_t((c[0].g * s + c[1].g * t) / n), uint8_t((c[0].b * s + c[1].b * t) / n), 255}; };
    if (u > v || !holes) c[2] = mix(2, 1, 3), c[3] = mix(1, 2, 3);
    else c[2] = mix(1, 1, 2), c[3] = {0, 0, 0, 0};
    uint32_t k;
    memcpy(&k, b + 4, 4);
    for (int i = 0; i < 16; ++i, k >>= 2) out[i] = c[k & 3];
}
inline Picture decodeMip(const std::string& f, Bytes in, int w, int h) {
    Picture o{w, h, std::vector<Pixel>(size_t(w) * h)};
    if (f == "PF_DXT1" || f == "PF_DXT3" || f == "PF_DXT5") {
        int unit = f == "PF_DXT1" ? 8 : 16;
        check(in.size() >= size_t((w + 3) / 4) * ((h + 3) / 4) * unit);
        const uint8_t* b = in.data();
        for (int y = 0; y < h; y += 4)
            for (int x = 0; x < w; x += 4, b += unit) {
                Pixel q[16];
                decodeColour(b + unit - 8, q, unit == 8);
                if (f == "PF_DXT3") for (int i = 0; i < 16; ++i) q[i].a = uint8_t((b[i / 2] >> (i % 2 * 4) & 15) * 17);
                if (f == "PF_DXT5") {
                    int a[8] = {b[0], b[1]};
                    for (int i = 2; i < 8; ++i) a[i] = b[0] > b[1] ? (a[0] * (8 - i) + a[1] * (i - 1)) / 7 : i < 6 ? (a[0] * (6 - i) + a[1] * (i - 1)) / 5 : i == 6 ? 0 : 255;
                    uint64_t k = 0;
                    memcpy(&k, b + 2, 6);
                    for (int i = 0; i < 16; ++i, k >>= 3) q[i].a = uint8_t(a[k & 7]);
                }
                for (int i = 0; i < 16; ++i) if (y + i / 4 < h && x + i % 4 < w) o.p[size_t(y + i / 4) * w + x + i % 4] = q[i];
            }
    } else if (f == "PF_A8R8G8B8") {
        check(in.size() >= size_t(w) * h * 4);
        for (size_t i = 0; i < o.p.size(); ++i) o.p[i] = {in[4 * i + 2], in[4 * i + 1], in[4 * i], in[4 * i + 3]};
    } else if (f == "PF_G8") {
        check(in.size() >= size_t(w) * h);
        for (size_t i = 0; i < o.p.size(); ++i) o.p[i] = {in[i], in[i], in[i], in[i]};
    } else if (f == "PF_V8U8") {
        check(in.size() >= size_t(w) * h * 2);
        for (size_t i = 0; i < o.p.size(); ++i) o.p[i] = {uint8_t(in[2 * i] + 128), uint8_t(in[2 * i + 1] + 128), 255, 255};
    } else throw std::runtime_error("texture format " + f);
    return o;
}
inline std::vector<uint8_t> unpackLzo(Reader h) {
    check(h.get<unsigned>() == 0x9e2a83c1);
    int block = h.count(1 << 20);
    h.take(4);
    unsigned size = h.get<unsigned>();
    check(block && size <= (64u << 20));
    std::vector<uint8_t> out(size);
    Reader sizes{h.take(((size + block - 1) / block) * 8)};
    size_t at = 0;
    while (!sizes.bytes.empty()) {
        int c = sizes.count(2 << 20), n = sizes.count(block);
        auto src = h.take(c);
        check(at + n <= size);
        if (c == n) memcpy(out.data() + at, src.data(), n);
        else bake::expand({src}, std::span(out).subspan(at, n));
        at += n;
    }
    return out;
}
// raw mips no larger than limit (all: every one of them, otherwise the first that fits). A cube face is a texture too.
inline TextureInfo readTexture(Library& lib, const Package& p, int id, int limit, bool all) {
    TextureInfo t;
    std::string home = p.path(id);
    home = home.substr(0, home.find('.'));
    try {
        t.format = "PF_Unknown";
        auto r = p.properties(id, [&](const auto& k, Reader v) {
            if (k == "Format") t.format = p.name(v);
            else if (k == "SizeX") t.w = v.i();
            else if (k == "SizeY") t.h = v.i();
            else if (k == "SRGB") t.srgb = v.i() != 0;
            else if (k == "AddressX") t.clampX = p.name(v) == "TA_Clamp";
            else if (k == "AddressY") t.clampY = p.name(v) == "TA_Clamp";
            else if (k.starts_with("UnpackM")) (k[7] == 'i' ? t.unpackMin : t.unpackMax)[k.size() > 9 ? (k[10] - '0') & 3 : 0] = v.get<float>();
        });
        r.take(16);
        int mips = r.count(16);
        for (int i = 0; i < mips; ++i) {
            int flags = r.i(), n = r.i(), disk = r.i(), offset = r.i();
            Bytes in;
            if (!(flags & 0x21) && disk > 0) in = r.take(disk);
            int w = r.i(), h = r.i();
            if (std::max(w, h) > limit && i + 1 < mips) continue;
            if (flags & 0x20 || disk <= 0) continue;
            if (flags & 1) {
                auto *there = lib.file(home), *raw = there ? there : lib.file(p.file); // one of the map's own, or its package is missing
                if (!raw) continue;
                if (offset < 0 || size_t(offset) > raw->bytes.size() || size_t(disk) > raw->bytes.size() - offset) { if (there) lib.bad(home); continue; }
                in = raw->bytes.subspan(offset, disk);
            }
            std::vector<uint8_t> data;
            if (flags & 0x10) { data = unpackLzo({in}); in = data; }
            check(int(in.size()) == n);
            t.mips.push_back(decodeMip(t.format, in, w, h));
            if (!all) break;
        }
        if (t.mips.empty()) t.error = "no mip of " + p.path(id);
    } catch (const std::exception& e) {
        t.error = e.what() + std::string(" in ") + p.path(id);
    }
    return t;
}
} // namespace city
