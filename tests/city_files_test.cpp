// The prepared city must never harm the game, whatever is in its file. A small made-up city goes through the tool's own writer, is then damaged in every
// number, cut off at every length and changed at random, and is read as the game reads it. What is let through is used the way the graphics card would.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <cstdio>
#pragma comment(lib, "psapi.lib")
int writesLeft = -1;                                                        // then the disk is full
size_t Disk(const void* p, size_t size, size_t n, FILE* f) { return !writesLeft ? 0 : (--writesLeft, fwrite(p, size, n, f)); }
int Quiet(const char*, ...) { return 0; }
#define fwrite Disk
#define printf Quiet
#include "../tools/city/pack_file.h"
#undef fwrite
#undef printf
#include "../tools/city/world.h"
#include "city_test.h"

namespace {
uint32_t Random() { static uint32_t x = 0x31415926u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }

// Memory that ends where a page begins that nobody may touch
struct Guarded {
    static constexpr size_t room = 1 << 20;
    char* base = (char*)VirtualAlloc(nullptr, room + 4096, MEM_RESERVE, PAGE_NOACCESS);
    Guarded() { CHECK(base && VirtualAlloc(base, room, MEM_COMMIT, PAGE_READWRITE)); }
    char* Put(const char* from, size_t bytes) { CHECK(bytes <= room); return (char*)memcpy(base + room - bytes, from, bytes); }
};

// Two level parts: a glass wall with a mask on a solid house, and a poster with holes beside glass without a mask
city::Scene Make() {
    using namespace city;
    Scene s;
    auto texture = [&](uint32_t w, uint32_t h, uint32_t mips, uint32_t kind) {
        const uint32_t at = uint32_t(s.texels.size());
        for (uint32_t k = 0; k < mips; ++k) for (uint64_t n = ub::city::MipBytes(kind == 3 ? UbCityE5B9G9R9 : kind == 4 ? UbCityBC7 : UbCityBC1, std::max(w >> k, 1u), std::max(h >> k, 1u)); n--;) s.texels.push_back(uint8_t(Random()));
        s.textures.push_back({ w, h, mips, kind, at, uint32_t(s.texels.size()) - at });
        return uint32_t(s.textures.size() - 1);
    };
    const uint32_t wall = texture(16, 8, 5, 1), poster = texture(16, 8, 5, 2), light = texture(8, 8, 2, 4), sky = texture(8, 4, 1, 3), cube = texture(8, 4, 1, 3);
    const uint32_t flags[4] = { 0, Glass, CutOut | TwoSided, Glass | Glowing };
    for (uint32_t i = 0; i < 4; ++i) {
        Material m{};
        m.colour = i == 2 ? poster : wall; m.glow = i == 3 ? wall : none; m.flags = flags[i]; m.uv[0] = m.uv[1] = 1; m.name = uint32_t(s.names.size());
        for (int k = 0; k < 3; ++k) m.tint[k] = m.glowTint[k] = .5f;
        s.materials.push_back(m);
        for (char c : { 'm', char('0' + i), char(0) }) s.names.push_back(c);
        s.mirrors.push_back({ i == 1 ? wall : city::none, { float(i & 1), float(i & 1), float(i & 1) }, .1f, .9f, 5, 0, { 0, 0, 0 }, i == 3 });
        s.panes.push_back({ i == 1 ? uint32_t(Pane::Masked) : i == 3 ? uint32_t(Pane::Everywhere) : uint32_t(Pane::Nothing) });
    }
    for (uint32_t i = 0; i < Pane::bytes; ++i) s.paneTexels.push_back(i % 3 ? 255 : 0);
    for (uint32_t m = 0; m < 2; ++m) {                                      // a box of 12 triangles, half of it another material
        s.meshes.push_back({ uint32_t(s.vertices.size()), 8, uint32_t(s.sections.size()), 2, { 0, 0, 0 }, { 400, 300, 200 } });
        for (int k = 0; k < 8; ++k) {
            for (float f : { k & 1 ? 400.f : 0.f, k & 2 ? 300.f : 0.f, k & 4 ? 200.f : 0.f }) s.positions.push_back(f);
            s.vertices.push_back({ float(k & 1) * 2, float(k >> 2) + float(k & 2), uint16_t(k * 8191), uint16_t(k * 4095) });
        }
        const uint32_t box[36] = { 0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3 };
        for (uint32_t k = 0; k < 2; ++k) s.sections.push_back({ uint32_t(s.indices.size()) + 18 * k, 6, -8, -8 });
        s.indices.insert(s.indices.end(), box, box + 36);
    }
    for (uint32_t i = 0; i < 6; ++i) {
        Instance o{};
        o.place[0] = o.place[5] = o.place[10] = 1; o.place[3] = 1000.f * i;
        o.mesh = i & 1; o.part = i / 3; o.firstMaterial = uint32_t(s.instanceMaterials.size());
        for (uint32_t m : { i / 3 * 2, i / 3 * 2 + 1 }) s.instanceMaterials.push_back(m);
        o.lightTexture = i % 3 ? none : light; o.firstLight = i % 3 == 1 ? uint32_t(s.vertexLight.size()) : none; o.lightUV[0] = o.lightUV[1] = 1;
        if (i % 3 == 1) for (int k = 0; k < 8; ++k) s.vertexLight.push_back(Random());
        for (float& f : o.light) f = 1;
        s.instances.push_back(o);
    }
    for (uint32_t i = 0; i < 2; ++i) { Part p{ "", 3 * i, 3, 0, 0, { 3000.f * i, 0, 0 }, { 3000.f * i + 2400, 300, 200 } }; strcpy_s(p.name, i ? "town_a" : "town_p"); s.parts.push_back(p); }
    Environment e{};
    e.skyTexture = sky; e.cubeTexture = cube; e.cubeScale[0] = e.cubeScale[1] = e.cubeScale[2] = 1;
    s.environment.push_back(e);
    s.points = { 1, 2, 3 };
    s.sources.push_back({ "tool", 0, revision, 0 }); s.sources.push_back({ "town_p.me1", 5, 6, 7 });
    return s;
}

std::vector<char> Bytes(const std::string& name) {
    FILE* f = nullptr; fopen_s(&f, name.c_str(), "rb"); CHECK(f); std::vector<char> r; char b[4096];
    for (size_t n; (n = fread(b, 1, sizeof b, f)) != 0;) r.insert(r.end(), b, b + n);
    fclose(f); return r;
}
void Write(const std::string& name, const std::vector<char>& d) { FILE* f = nullptr; fopen_s(&f, name.c_str(), "wb"); CHECK(f && fwrite(d.data(), 1, d.size(), f) == d.size() && !fclose(f)); }

// What the card does with a city, by itself: every place it reads from is looked at here, with nothing taken from the loader's own checks.
void Use(const Tables& t, const std::vector<std::vector<char>>& textures, const std::vector<std::array<std::vector<char>, UbCityStreamCount>>& streams) {
    auto there = [&](uint32_t p) { if (p != 0xffff) CHECK((p >> 10) < t.h->classes && (p & 1023) < t.classes[p >> 10].layers); };
    uint64_t images = 0, masks = 0;
    for (uint32_t i = 0; i < t.h->classes; ++i) { images += uint64_t(t.classes[i].layers) * t.classes[i].mips; if (t.classes[i].format == UbCityR8) masks = t.classes[i].layers; }
    CHECK(images == textures.size());
    for (uint32_t i = 0; i < t.h->materials; ++i) { auto& m = t.materials[i]; there(m.textures & 0xffff); there(m.textures >> 16); if (m.mirror & 0x10000) there(m.mirror & 0xffff); }
    there(t.h->environment.skyTexture); there(t.h->environment.cubeTexture);
    for (auto& s : streams) {
        auto n = [&](int k) { return s[k].size() / kStride[k]; };
        std::vector<uint32_t> way{ 0 }; size_t steps = 0;
        while (!way.empty()) {                                              // every ray at once: a circle would never end
            const uint32_t at = way.back(); way.pop_back();
            CHECK(at < n(UbCityNodes) && ++steps <= 100000);
            UbCityNode q; memcpy(&q, &s[UbCityNodes][at * sizeof q], sizeof q);
            for (int k = 0; k < 4; ++k) if (!(q.lo[0][k] > q.hi[0][k])) { if (q.child[k] >> 26) CHECK(uint64_t(q.child[k] & 0x3ffffff) + (q.child[k] >> 26) <= n(UbCityTriangles)); else way.push_back(q.child[k]); }
        }
        CHECK(n(UbCityShades) == n(UbCityTriangles));
        for (size_t i = 0; i < n(UbCityShades); ++i) { UbCityShade q; memcpy(&q, &s[UbCityShades][i * sizeof q], sizeof q); CHECK((q.material & 0xffff) < t.h->materials); there(q.material >> 16); }
        for (size_t i = 0; i < n(UbCityGlassVertices); ++i) { UbCityGlassVertex q; memcpy(&q, &s[UbCityGlassVertices][i * sizeof q], sizeof q); CHECK(q.plane < n(UbCityPlanes) && ((q.mask & UbCityNoMask) == UbCityNoMask || (q.mask & UbCityNoMask) < masks)); }
        for (int k : { UbCityGlassIndices, UbCitySolidIndices }) for (size_t i = 0; i < n(k); ++i) { uint32_t q; memcpy(&q, &s[k][i * 4], 4); CHECK(q < n(k == UbCityGlassIndices ? UbCityGlassVertices : UbCitySolidVertices)); }
    }
    for (uint32_t i = 0; i < t.h->parts; ++i) for (uint32_t k = 0; k < t.parts[i].chunks; ++k) { auto& c = t.chunks[t.parts[i].firstChunk + k]; CHECK(uint64_t(c.firstIndex) + c.indexCount <= streams[i][c.glass ? UbCityGlassIndices : UbCitySolidIndices].size() / 4); }
}

// The file as the game reads it, every piece at the edge of forbidden memory. True: it was let through, and then all of it was used.
bool Load(const std::vector<char>& file) {
    static Guarded first, tables, piece;
    if (file.size() < sizeof(FileHead)) return false;
    const FileHead& h = *(const FileHead*)first.Put(file.data(), sizeof h);
    if (Wrong(h, file.size())) return false;
    Tables t;
    if (!t.Look(tables.Put(file.data(), h.head))) return false;
    std::vector<std::vector<char>> textures;
    std::vector<std::array<std::vector<char>, UbCityStreamCount>> streams(h.parts);
    auto from = [&](uint64_t at, uint64_t bytes) { CHECK(at <= file.size() && bytes <= file.size() - at); return piece.Put(&file[0] + size_t(at), size_t(bytes)); };
    for (uint32_t i = 0; i < h.textures; ++i) {
        const char* d = from(t.textures[i].at, t.textures[i].bytes);
        if (!t.Same(i, d)) return false;
        textures.emplace_back(d, d + t.textures[i].bytes);
    }
    for (uint32_t i = 0; i < h.parts; ++i) for (uint32_t k = 0; k < UbCityStreamCount; ++k) for (uint32_t at = 0; at < t.parts[i].counts[k]; at += PerBlock(k)) {
        const uint32_t n = std::min(PerBlock(k), t.parts[i].counts[k] - at);
        const char* d = from(t.parts[i].at[k] + uint64_t(at) * kStride[k], uint64_t(n) * kStride[k]);
        if (!t.Same(t.parts[i], k, at, n, d) || !t.Inside(t.parts[i], k, at, n, d)) return false;
        streams[i][k].insert(streams[i][k].end(), d, d + size_t(n) * kStride[k]);
    }
    Use(t, textures, streams);
    return true;
}
DWORD Handles() { DWORD n = 0; GetProcessHandleCount(GetCurrentProcess(), &n); return n; }
size_t Private() { PROCESS_MEMORY_COUNTERS m{ sizeof m }; GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m); return m.PagefileUsage; }
size_t Files(const std::string& in) { size_t n = 0; for (auto& e : std::filesystem::directory_iterator(in)) n += e.is_regular_file(); return n; }

std::string home, pack, scene;
// The module's own reader, thread and all. Null: this file is let through, every piece of it.
const char* Read() {
    auto f = std::make_shared<File>();
    _snwprintf_s(f->path, _TRUNCATE, L"%hs", pack.c_str());
    Wake(f);
    while (!f->opened) Sleep(0);
    if (f->opened < 0) return f->why;
    const char* why = nullptr;
    auto fetch = [&](Slot& s) { s.data = f->slots[0].data; if (!why) why = f->Fetch(s); };
    for (uint32_t i = 0; i < f->t.h->textures; ++i) { Slot s; s.texture = true; s.first = i; s.count = 1; s.at = f->t.textures[i].at; s.bytes = f->t.textures[i].bytes; fetch(s); }
    return why;
}

void Shorten(size_t n) { HANDLE f = CreateFileA(pack.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr); CHECK(f != INVALID_HANDLE_VALUE); SetFilePointer(f, LONG(n), nullptr, FILE_BEGIN); CHECK(SetEndOfFile(f)); CloseHandle(f); }
const uint32_t kBad[] = { 0, ~0u, 0x7fffffff, 0x80000000, 1, 2 };           // the last two: one more, one less
uint32_t Bad(uint32_t was, int k) { return k == 4 ? was + 1 : k == 5 ? was - 1 : kBad[k]; }

void Packed(const std::vector<char>& file) {
    CHECK(Load(file));
    const FileHead h = *(const FileHead*)file.data();
    // which bytes count: all but the gaps, and the sources, which the game does not read
    std::vector<char> counts(file.size());
    auto mark = [&](uint64_t at, uint64_t n) { for (; n; --n) counts[size_t(at++)] = 1; };
    Tables t; CHECK(t.Look(file.data())); mark(0, h.head);
    auto valid = [&](uint32_t mask) {
        UbCityGlassVertex v{};
        v.mask = mask;
        return t.Inside(t.parts[0], UbCityGlassVertices, 0, 1, &v);
    };
    CHECK(valid(UbCityWindow | UbCityNoMask) && valid(UbCityWindow | UbCityPaint));
    CHECK(!valid(UbCityWindow | UbCityPaint | UbCityNoMask) && !valid(UbCityPaint));
    CHECK(!valid(UbCityWindow | t.masks) && !valid(1u << 24));
    CHECK(t.masks && !valid(UbCityWindow | UbCityBoost | (t.masks - 1)));
    ++t.masks;
    CHECK(valid(UbCityWindow | UbCityBoost) && !valid(UbCityBoost));
    CHECK(!valid(UbCityWindow | UbCityBoost | UbCityPaint));
    --t.masks;
    CHECK(!valid(UbCityWindow | UbCityFine) && !valid(UbCityWindow | UbCityPaint | UbCityFine));
    const auto original = t.masks;
    t.masks = 64;
    CHECK(valid(UbCityWindow | UbCityPaint | UbCityFine) && !valid(UbCityWindow | UbCityPaint | UbCityFine | 1));
    CHECK(!valid(UbCityWindow | UbCityBoost | UbCityFine));
    ++t.masks;
    CHECK(valid(UbCityWindow | UbCityBoost | UbCityFine));
    t.masks = original;
    for (uint32_t i = 0; i < h.textures; ++i) mark(t.textures[i].at, t.textures[i].bytes);
    for (uint32_t i = 0; i < h.parts; ++i) for (uint32_t k = 0; k < UbCityStreamCount; ++k) mark(t.parts[i].at[k], uint64_t(t.parts[i].counts[k]) * kStride[k]);
    size_t tried = 0, through = 0;
    // with the old sums everything is refused; with new ones it may be let through, and then does no harm
    auto both = [&](std::vector<char>& d, size_t at, size_t n) {
        bool counted = false;
        for (size_t i = at; i < std::min(at + n, d.size()); ++i) counted |= counts[i] && d[i] != file[i];
        CHECK(Load(d) == !counted); Seal(d); ++tried; through += Load(d);
    };
    std::vector<char> d;
    for (size_t at = 0; at + 4 <= file.size(); at += 4) for (int k = 0; k < 6; ++k) {
        d = file;
        uint32_t& word = *(uint32_t*)&d[at];
        const uint32_t was = word;
        word = Bad(was, k);
        if (word != was) both(d, at, 4);
    }
    printf("packed: %zu numbers in %zu bytes changed, %zu let through with new sums and used without harm\n", tried, file.size(), through);
    // the fields that decide about places: no value but the right one, sums or not (but 7 or 8 wide are as many blocks, and one element more or less may still end in the same gap)
    for (size_t at = sizeof h; at < h.head; at += 4) {
        const size_t classes = sizeof h + h.classes * sizeof(UbCityClass), materials = classes + h.materials * sizeof(UbCityMaterial), textures = materials + h.textures * sizeof(FileTexture);
        const bool part = at >= textures && at < textures + h.parts * sizeof(FilePart);
        const size_t in = part ? (at - textures) % sizeof(FilePart) : 0;
        const bool places = (at < classes && (at - sizeof h) % sizeof(UbCityClass) >= 8) || (at >= materials && at < textures) || (part && ((in >= 48 && in < offsetof(FilePart, top)) || in == offsetof(FilePart, chunks) || in == offsetof(FilePart, firstChunk) || in >= offsetof(FilePart, firstSum)));
        if (places) for (int k = 0; k < (part && in < offsetof(FilePart, top) ? 4 : 6); ++k) { d = file; uint32_t& w = *(uint32_t*)&d[at]; const uint32_t was = w; w = Bad(was, k); if (w == was) continue; Seal(d); if (Load(d)) { printf("FAIL: number at %zu let through as %u, was %u\n", at, w, was); exit(1); } }
    }
    tried = through = 0;
    for (int i = 0; i < 20000; ++i) { d = file; const size_t at = (Random() >> 4) % d.size(); d[at] ^= char(1 + (Random() >> 8) % 255); both(d, at, 1); }
    printf("packed: %zu random bytes changed, %zu let through with new sums and used without harm\n", tried, through);
    for (size_t at = 0; at < file.size(); at += 512) { d = file; std::fill(d.begin() + at, d.begin() + std::min(at + 512, d.size()), char(0)); if (d != file) both(d, at, 512); }
    for (size_t n = 0; n < file.size(); ++n) CHECK(!Load({ file.begin(), file.begin() + n }));
    d = file; d.push_back(0); CHECK(!Load(d));
    d = file; { auto name = (char*)((const char*)t.parts - file.data() + d.data()); memset(name, 'x', 48); Seal(d); CHECK(!Load(d)); memset(name, 0, 48); Seal(d); CHECK(!Load(d)); }
    d = file; ((FilePart*)((const char*)t.parts - file.data() + d.data()))->top = 0; Seal(d); CHECK(!Load(d)); // no node of it would ever come under the joined top
    d = file; ((UbCityNode*)&d[size_t(t.parts[0].at[UbCityNodes])])->lo[0][0] = NAN; Seal(d); CHECK(!Load(d));     // the renderer would take it for no child, a ray for one
    d = file; { auto& n = ((FilePart*)((const char*)t.parts - file.data() + d.data()))->counts[UbCityShades]; n += n & 1 ? 1 : -1; Seal(d); CHECK(!Load(d)); }    // fills the same place, but a hit triangle has no shade

    // the same through the module: file after file, nothing stays open and no memory is lost
    Write(pack, file); CHECK(!Read());
    const DWORD handles = Handles(); const size_t memory = Private();
    for (size_t n = file.size(); n; n -= std::min<size_t>(n, n < 300 ? 7 : 211)) { Shorten(n - 1); const char* why = Read(); CHECK(why && !strcmp(why, n - 1 < sizeof h ? "cannot be read" : "is cut off")); }
    d = file; ++*(uint32_t*)&d[8]; Write(pack, d); CHECK(!strcmp(Read(), "is of another version"));
    d = file; ++d[300]; Write(pack, d); CHECK(!strcmp(Read(), "is damaged") && GetFileAttributesA(pack.c_str()) != INVALID_FILE_ATTRIBUTES);
    d = file; ++d[size_t(t.textures[3].at)]; Write(pack, d); CHECK(!strcmp(Read(), "is damaged")); Sleep(20);
    CHECK(GetFileAttributesA(pack.c_str()) == INVALID_FILE_ATTRIBUTES);     // the tool makes it anew
    CHECK(!strcmp(Read(), "is not there")); Sleep(20);
    CHECK(Handles() <= handles && Private() < memory + (2u << 20));

    // no addresses left, as in the largest chapters of the game
    Write(pack, file);
    auto f = std::make_shared<File>(); _snwprintf_s(f->path, _TRUNCATE, L"%hs", pack.c_str());
    std::vector<void*> all; all.reserve(100000);
#ifndef __SANITIZE_ADDRESS__                                                // it ends the program when there is no memory
    for (size_t n = 64u << 20; n >= 65536; n /= 2) while (void* p = VirtualAlloc(nullptr, n, MEM_RESERVE, PAGE_NOACCESS)) if (all.size() < all.capacity()) all.push_back(p); else break;
    Wake(f); while (!f->opened) Sleep(0);
    const int opened = f->opened; const std::string why = f->why;
    for (void* p : all) VirtualFree(p, 0, MEM_RELEASE);
    CHECK(opened < 0 && why == "finds no memory" && f->handle == INVALID_HANDLE_VALUE); f.reset(); CHECK(!Read());
#endif
}

// The same for the scenes the test programs of the tool read
void Scenes(const std::vector<char>& file) {
    size_t tried = 0, through = 0;
    auto read = [&](const std::vector<char>& d) {
        Write(scene, d); ++tried;
        city::Scene s; s.points = { 7 };
        if (!s.load(scene)) { CHECK(s.points.size() == 1 && s.vertices.empty()); return false; }
        if (++through % 16) return true;
        city::World w; w.s = std::move(s); w.build();
        for (int i = 0; i < 40; ++i) { city::World::Hit h; uint32_t m = city::none; w.look({ i * 150.f, -500, 100 }, city::unit({ .1f, 1, .02f * (i % 5) - .04f }), .001f, h, m); if (m != city::none) w.pane(h, { 0, 1, 0 }, .01f); }
        for (uint32_t i = 0; i < w.s.parts.size(); ++i) { const auto t = city::packTextures(w.s); if (t.classes.size() < 60) city::packPart(w.s, t, i); }
        return true;
    };
    CHECK(read(file));
    std::vector<char> d;
    auto dir = [&](size_t i) { return ((const city::Scene::Chunk*)&file[16])[i]; };
    const size_t chunks = *(const uint32_t*)&file[12], tables = 16 + chunks * sizeof(city::Scene::Chunk);
    std::vector<size_t> words;                                              // of the tables; places, texels and light may hold anything
    for (size_t at = 0; at < tables; at += 4) words.push_back(at);
    for (size_t i = 0; i < chunks; ++i) if (!strstr("POSN VERT TEXL VLIT PANT PONT", std::string(dir(i).tag, 4).c_str())) for (size_t at = 0; at < dir(i).count * dir(i).stride; at += 4) words.push_back(size_t(dir(i).offset) + at);
    for (size_t at : words) for (int k = at < tables ? 0 : 3; k < 6; ++k) { d = file; uint32_t& w = *(uint32_t*)&d[at]; w = Bad(w, k == 3 ? 1 : k); if (d != file) read(d); }
    for (size_t n = 0; n < file.size(); n += 1 + n / 32) CHECK(!read({ file.begin(), file.begin() + n }));
    printf("scenes: %zu changed, %zu let through and used without harm\n", tried, through);
    city::World empty; empty.s = Make(); empty.s.instances.clear(); for (auto& p : empty.s.parts) p.firstInstance = p.instances = 0;
    CHECK(empty.s.sound()); empty.build(); city::World::Hit h; CHECK(!empty.trace({ 0, 0, 0 }, { 0, 1, 0 }, h));
}

// A finished file or the old one, never something between
void Writing() {
    city::Scene s = Make();
    const auto old = Bytes(pack);
    const size_t files = Files(home);
    s.sources[1].time = 70;
    int n = 0;
    for (;; ++n) { writesLeft = n; const bool ok = city::savePack(s, pack); const bool full = writesLeft == 0; writesLeft = -1; if (ok) { CHECK(!full || n); break; } CHECK(Bytes(pack) == old && Files(home) == files); }
    CHECK(n > 10 && Bytes(pack) != old && Load(Bytes(pack)) && Files(home) == files);
    // one of the threads finds no memory: the caller hears of it, the program goes on
    bool out = false; try { city::parallel(1000, [](size_t i) { if (i == 7) throw std::bad_alloc(); }); } catch (const std::bad_alloc&) { out = true; } CHECK(out);
    // while the game reads the old one
    const auto second = Bytes(pack); s.sources[1].time = 8;
    HANDLE f = CreateFileA(pack.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr); CHECK(f != INVALID_HANDLE_VALUE);
    CHECK(city::savePack(s, pack)); CloseHandle(f); CHECK(Bytes(pack) != second);
    // somebody holds it and does not let go: the old one stays
    const auto third = Bytes(pack); s.sources[1].time = 9;
    f = CreateFileA(pack.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); CHECK(f != INVALID_HANDLE_VALUE);
    CHECK(!city::savePack(s, pack)); CloseHandle(f); CHECK(Bytes(pack) == third && Files(home) == files);
    CHECK(!city::savePack(s, home + "\\no\\town.pack"));
    // what the game would refuse is not written at all
    city::Scene w = Make(); w.panes[1].layer = 1; CHECK(!w.sound() && !city::savePack(w, pack) && Bytes(pack) == third);
    // nothing optional in it
    w = Make(); w.sources.clear(); w.paneTexels.resize(city::Pane::bytes); CHECK(w.save(scene)); city::Scene r; CHECK(r.load(scene) && r.sources.empty() && r.instances.size() == 6);
}
} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    char temp[MAX_PATH]; GetTempPathA(sizeof temp, temp);
    home = std::string(temp) + "ub_city_files" + std::to_string(GetCurrentProcessId()); CreateDirectoryA(home.c_str(), nullptr);
    pack = home + "\\town.pack", scene = home + "\\town.city";
    city::Scene s = Make();
    CHECK(s.sound() && city::savePack(s, pack) && s.save(scene));
    Packed(Bytes(pack));
    Scenes(Bytes(scene));
    Writing();
    std::filesystem::remove_all(home);
    printf("ok\n");
}
