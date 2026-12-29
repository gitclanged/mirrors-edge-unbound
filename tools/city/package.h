// Mirror's Edge PC cooked maps, package version 536/43. All offsets refer to
// the uncompressed package. Reject other layouts before reading native data.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace bake {
namespace fs = std::filesystem;
// Package identifiers and diagnostics are UTF-8. Actual file opens use fs::path.
inline std::string pathText(const fs::path& path) {
    const auto bytes = path.u8string();
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}
using Bytes = std::span<const uint8_t>;
inline void check(bool ok) {
    if (!ok) throw std::runtime_error("unsupported or truncated data");
}

struct Reader {
    Bytes bytes;
    Bytes take(size_t n) {
        check(n <= bytes.size());
        auto data = bytes.first(n);
        bytes = bytes.subspan(n);
        return data;
    }
    template <class T> T get() {
        T v;
        memcpy(&v, take(sizeof v).data(), sizeof v);
        return v;
    }
    int i() { return get<int>(); }
    int count(int max = 1000000) {
        int n = i();
        check(n >= 0 && n <= max);
        return n;
    }
    std::string str() {
        int n = i();
        check(n >= -4096 && n <= 4096);
        std::string s;
        if (n > 0)
            s.assign(reinterpret_cast<const char*>(take(n).data()), n - 1);
        else
            for (; n < 0; ++n) {
                auto ch = get<uint16_t>();
                if (ch) s += ch < 128 ? char(ch) : '?';
            }
        return s;
    }
    Bytes array(int stride) {
        check(i() == stride);
        return take(size_t(count(1 << 24)) * stride);
    }
};

inline std::vector<uint8_t> readFile(const fs::path& name, size_t limit = 256u << 20) {
    std::ifstream f(name, std::ios::binary | std::ios::ate);
    size_t n = size_t(f.tellg());
    check(n && n <= limit);
    std::vector<uint8_t> out(n);
    f.seekg(0);
    check(bool(f.read(reinterpret_cast<char*>(out.data()), n)));
    return out;
}

// LZO1X token decoder. Offsets may refer back into the same run.
inline void expand(Reader in, std::span<uint8_t> out) {
    size_t used = 0;
    auto byte = [&] { return int(in.get<uint8_t>()); };
    auto copy = [&](int n) {
        check(size_t(n) <= out.size() - used);
        memcpy(out.data() + used, in.take(n).data(), n);
        used += n;
    };
    auto run = [&](int length, int mask) {
        if (length) return length;
        int n = mask, v;
        while (!(v = byte())) {
            n += 255;
            check(size_t(n) <= out.size());
        }
        return n + v;
    };
    int prev = 0;
    if (!in.bytes.empty() && in.bytes[0] > 17) copy(prev = byte() - 17);
    for (;;) {
        int t = byte(), offset, len, next = t & 3;
        if (t < 16 && !prev) {
            copy(prev = run(t, 15) + 3);
            continue;
        }
        if (t < 16) {
            len = prev < 4 ? 2 : 3;
            offset = (prev < 4 ? 1 : 2049) + (t >> 2) + byte() * 4;
        } else if (t >= 64) {
            len = 1 + (t >> 5);
            offset = 1 + ((t >> 2) & 7) + byte() * 8;
        } else {
            len = 2 + run(t & (t < 32 ? 7 : 31), t < 32 ? 7 : 31);
            int v = in.get<uint16_t>();
            next = v & 3;
            offset = (v >> 2) + (t < 32 ? ((t & 8) << 11) : 1);
            if (!offset) {
                check(used == out.size() && in.bytes.empty());
                return;
            }
            if (t < 32) offset += 16384;
        }
        check(size_t(offset) <= used && size_t(len) <= out.size() - used);
        if (offset >= len) {
            memcpy(out.data() + used, out.data() + used - offset, len);
            used += len;
        } else
            while (len--) {
                out[used] = out[used - offset];
                ++used;
            }
        if (next) copy(next);
        prev = next;
    }
}

struct Object {
    int type, outer, archetype;
    std::string name;
    uint64_t flags;
    Bytes data;
};
struct Package {
    std::vector<uint8_t> storage;
    std::vector<std::string> names, imports;
    struct Import {
        std::string kind;
        int outer;
    };
    std::vector<Import> importInfo;
    std::string file; // stem, lower case
    std::vector<Object> objects{Object{}};

    Reader at(size_t offset) const {
        check(offset <= storage.size());
        return {Bytes(storage).subspan(offset)};
    }
    std::string name(Reader& r) const {
        auto& s = names.at(r.i());
        int n = r.count(1 << 28);
        return n ? s + "_" + std::to_string(n - 1) : s;
    }
    const std::string& type(int idx) const {
        int ref = objects.at(idx).type;
        return ref < 0 ? imports.at(~ref) : objects.at(ref).name;
    }
    // full name of an export (id > 0) or import (id < 0), lower case, package first
    std::string path(int id) const {
        std::string s;
        for (int i = id; i;) {
            const auto& n = i > 0 ? objects.at(i).name : imports.at(~i);
            s = s.empty() ? n : n + "." + s;
            i = i > 0 ? objects.at(i).outer : importInfo.at(~i).outer;
        }
        for (char& c : s) c = char(tolower(static_cast<unsigned char>(c)));
        return s;
    }
    std::string kind(int id) const { return id > 0 ? type(id) : id < 0 ? importInfo.at(~id).kind : ""; }
    template <class Fn> Reader properties(int id, Fn visit) const {
        const auto& obj = objects.at(id);
        Reader r{obj.data};
        if (obj.flags & (uint64_t(1) << 57)) r.take(28);
        r.take(type(id).ends_with("Component") ? 8 : 4);
        for (;;) {
            auto key = name(r);
            if (key == "None") return r;
            auto kind = name(r);
            int n = r.count(1 << 26);
            if (int at = r.i()) key += "[" + std::to_string(at) + "]";
            if (kind == "StructProperty") r.take(8);
            if (kind == "BoolProperty" && !n) n = 4;
            visit(key, Reader{r.take(n)});
        }
    }

    explicit Package(const fs::path& path) {
        constexpr unsigned tag = 0x9e2a83c1;
        auto raw = readFile(path);
        Reader r{raw};
        check(r.get<unsigned>() == tag && r.get<uint16_t>() == 536 && r.get<uint16_t>() == 43);
        r.take(4);
        r.str();
        r.take(4);
        int nn = r.count(), no = r.i(), ne = r.count(), eo = r.i(), ni = r.count(), io = r.i();
        r.take(20);
        r.take(12 * r.count(4096) + 8);
        int codec = r.i(), chunks = r.count(4096);
        if (!chunks)
            storage = std::move(raw);
        else {
            check(codec == 2);
            struct Chunk {
                unsigned start, size, packed, length;
            };
            std::vector<Chunk> entries;
            unsigned end = 0;
            for (int k = 0; k < chunks; ++k) {
                auto q = r.get<Chunk>();
                check(q.start >= end && q.start <= (384u << 20) && q.size <= (384u << 20) - q.start);
                end = q.start + q.size;
                entries.push_back(q);
            }
            storage.resize(end);
            for (auto q : entries) {
                Reader whole{raw};
                whole.take(q.packed);
                Reader header{whole.take(q.length)};
                check(header.get<unsigned>() == tag);
                int block = header.count(1 << 20);
                header.take(4);
                check(block && header.get<unsigned>() == q.size);
                Reader sizes{header.take(((q.size + block - 1) / block) * 8)};
                size_t pos = q.start;
                while (!sizes.bytes.empty()) {
                    int packed = sizes.count(2 << 20), n = sizes.count(block);
                    check(pos + n <= q.start + q.size);
                    auto src = header.take(packed);
                    if (packed == n)
                        memcpy(storage.data() + pos, src.data(), n);
                    else
                        expand({src}, std::span(storage).subspan(pos, n));
                    pos += n;
                }
                check(pos == q.start + q.size);
            }
        }
        file = pathText(path.stem());
        for (char& c : file) c = char(tolower(static_cast<unsigned char>(c)));
        auto nr = at(no), ir = at(io), er = at(eo);
        for (int k = 0; k < nn; ++k) {
            names.push_back(nr.str());
            nr.take(8);
        }
        for (int k = 0; k < ni; ++k) {
            ir.take(8);
            auto kind = name(ir);
            int outer = ir.i();
            importInfo.push_back({kind, outer});
            imports.push_back(name(ir));
        }
        for (int k = 0; k < ne; ++k) {
            Object o{};
            o.type = er.i();
            er.take(4);
            o.outer = er.i();
            o.name = name(er);
            o.archetype = er.i();
            o.flags = er.get<uint64_t>();
            int n = er.i(), start = er.i();
            o.data = at(start).take(n);
            er.take(12 * er.count() + 4);
            er.take(4 * er.count() + 20);
            objects.push_back(std::move(o));
        }
    }
};
} // namespace bake
