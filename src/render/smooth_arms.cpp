// Faith's first-person arms only. Keep stock indices and vertices as a prefix.
// The section submitted to every main-view pass selects one of two index ranges.
#include "../core/core.h"
#include <d3d9.h>
#include <emmintrin.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
using ub::At;
using Index = uint16_t;
struct Point {
    float x, y, z;
    Point operator+(Point b) const { return {x+b.x, y+b.y, z+b.z}; }
    Point operator-(Point b) const { return {x-b.x, y-b.y, z-b.z}; }
    Point operator*(float k) const { return {x*k, y*k, z*k}; }
};
float Dot(Point a, Point b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
Point Cross(Point a, Point b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
float Length(Point p) { return std::sqrt(Dot(p, p)); }
Point Unit(Point p) { return p * (1.f / std::max(Length(p), 1e-10f)); }
struct Packed {
    uint8_t x, y, z, w;
    Point Direction() const { return Unit({x-127.5f, y-127.5f, z-127.5f}); }
};
struct Vertex {
    Point p;
    Packed tangent, normal;
    uint8_t bone[4], weight[4];
    uint16_t uv[2];
};
struct Posed {
    Point p;
    Packed tangent, normal;
    float uv[6];
};
struct Section { uint16_t material, chunk; unsigned first; uint16_t triangles, pad; };
struct Chunk {
    int first;
    char pad[24];
    const uint16_t* bones;
    int count, capacity, rigid, soft, influences;
};
static_assert(sizeof(Vertex) == 32 && sizeof(Posed) == 44 && sizeof(Chunk) == 0x34 && sizeof(Section) == 12);

uint32_t Hash(const void* data, unsigned bytes) {
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < bytes; ++i) h = (h ^ static_cast<const uint8_t*>(data)[i]) * 16777619u;
    return h;
}

struct Model {
    unsigned vertices, triangles, parts;
    uint32_t vb, ib;
    struct Part { unsigned triangles, first, bones, palette; } part[3];
};
// One UV pair in both cooked streams. These fingerprints include positions,
// packed frames, all bone slots and weights, UVs, winding and index order.
constexpr Model upper{4037, 6876, 2, 0x9FDF9744, 0x1EF9EE3F,
    {{4967,0,44,0xB252C3F1}, {1909,2903,16,0x4F8DBB27}}};
constexpr Model lower{3120, 5378, 3, 0x0A38D522, 0x69A5126F,
    {{158,0,4,0x4D10E677}, {4581,114,12,0xD5C5CF57}, {639,2752,5,0x4C3896CA}}};

// Averaging the lower-body weights reversed faces in real jumps and slides.
// Retain that case for the offline GPU replay only. No leg VB hook in the DLL.
#ifdef UB_ARM_GPU
constexpr bool replayLegs = true;
#else
constexpr bool replayLegs = false;
#endif

// Only positive, finite half UVs in [0,1] occur in this lower-body stream.
// Average in units of 2^-25, then round once to the nearest half.
uint16_t AverageUV(unsigned a, unsigned b) {
    auto units = [](unsigned h) { return h < 1024 ? h : ((h & 1023) + 1024) << ((h >> 10) - 1); };
    unsigned v = units(a) + units(b), e = 0;
    while ((v >> (e+1)) >= 2048) ++e;
    return uint16_t((e << 10) + ((v + (1u << e)) >> (e+1)));
}
Packed Bisect(Packed a, Packed b) {
    Point p = a.Direction() + b.Direction();
    if (Dot(p,p) < .01f) return a;
    p = Unit(p);
    auto pack = [](float v) { return uint8_t(std::clamp(int(v*127.5f + 128.f), 0, 255)); };
    return {pack(p.x), pack(p.y), pack(p.z), a.w};
}
bool Merge(Vertex& m, const Vertex& a, const Vertex& b, const Chunk& chunk) {
    // Sort by skeleton bone for ties. Duplicate vertices in different palettes
    // must add the same floats in the same order, including after quantisation.
    struct Influence { int slot, weight; } items[8]{};
    int count = 0;
    for (auto v : {&a, &b}) for (int k = 0; k < 4; ++k) if (v->weight[k]) {
        int slot = v->bone[k], j = 0;
        if (slot >= chunk.count) return false;
        while (j < count && items[j].slot != slot) ++j;
        if (j == count) items[count++].slot = slot;
        items[j].weight += v->weight[k];
    }
    if (!count || count > 4) return false;
    std::sort(items, items + count, [&](Influence x, Influence y) {
        return x.weight != y.weight ? x.weight > y.weight : chunk.bones[x.slot] < chunk.bones[y.slot];
    });
    int sum = 0;
    for (int i = 0; i < count; ++i) {
        m.bone[i] = uint8_t(items[i].slot);
        m.weight[i] = uint8_t(items[i].weight / 2);
        sum += m.weight[i];
    }
    for (int i = 0; i < count && sum < 255; ++i) if (items[i].weight & 1) { ++m.weight[i]; ++sum; }
    return sum == 255;
}

// Cubic PN edge evaluated at t=1/2. Freeze the two signed tangent-plane
// distances in bind pose, let the engine pose both endpoints and directions.
// 16 fractional bits, 1 unit = 1 cm. Hard/split/open edges have zero offsets.
// Dword offsets up to 44,396 for this particular stream. Avoid two integer
// multiplies on the path to each of the four dependent SIMD loads.
struct Edge { uint16_t a, b; int16_t u, v; float uv[2]; };
constexpr unsigned words = sizeof(Posed)/4;
float UV(uint16_t h) {
    if (!(h & 0x7C00)) return 0; // match the engine's half reader
    uint32_t bits = ((h & 0x7FFFu) << 13) + 0x38000000u + ((h & 0x8000u) << 16);
    float value;
    memcpy(&value, &bits, 4);
    return value;
}
struct Plan {
    unsigned original = 0;
    unsigned flat = 0;
    std::vector<Index> indices;              // original first, four children per face after it
    std::vector<Vertex> legs;                // complete static GPU stream
    std::vector<Edge> edges;                 // dynamic extension only
    unsigned Size() const { return legs.empty() ? original + unsigned(edges.size()) : unsigned(legs.size()); }
    unsigned Bytes() const { return Size() * (legs.empty() ? sizeof(Posed) : sizeof(Vertex)); }
};

struct Side {
    unsigned key, offset;
    Index opposite;
    unsigned chunk;
    bool pin;
};
// Where the hand folds back on itself even a small curved offset can carry
// a midpoint outside its parent. Keep the entire narrow or heavily blended
// face linear. A single incident face is enough to constrain a shared edge.
bool Fold(const Vertex& a, const Vertex& b, const Vertex& c) {
    if (a.weight[0]==255 && b.weight[0]==255 && c.weight[0]==255 &&
        a.bone[0]==b.bone[0] && b.bone[0]==c.bone[0]) return false;
    if (a.bone[0] != b.bone[0] || b.bone[0] != c.bone[0] ||
        std::min({a.weight[0],b.weight[0],c.weight[0]}) < 144) return true;
    Point d = b.p-a.p, e = c.p-a.p, f = c.p-b.p;
    return Length(Cross(d,e)) < .22f * std::max({Dot(d,d),Dot(e,e),Dot(f,f)});
}
bool Split(Plan& plan, const Vertex* points, unsigned n, const Index* indices, unsigned triangles,
           const Section* sections, unsigned parts, const Chunk* chunks, bool gpu) {
    if (!n || n > UINT16_MAX || !triangles || triangles > UINT16_MAX || !parts) return false;
    const unsigned end = triangles * 3;
    plan.original = n;
    plan.indices.assign(indices, indices + end);
    plan.indices.resize(end * 5);
    if (gpu) plan.legs.assign(points, points + n);
    std::vector<Side> sides;
    sides.reserve(end);
    for (unsigned part = 0, start = 0; part < parts; ++part) {
        const Section& section = sections[part];
        if (section.first != start || section.chunk != part || !section.triangles ||
            section.triangles > UINT16_MAX / 4 || start + section.triangles * 3 > end) return false;
        const Chunk& c = chunks[part];
        if (c.first < 0 || c.rigid < 0 || c.soft < 0 || unsigned(c.first) + unsigned(c.rigid) + unsigned(c.soft) > n) return false;
        for (unsigned t = 0; t < section.triangles; ++t, start += 3) {
            auto f = indices + start;
            for (int j = 0; j < 3; ++j)
                if (f[j] < c.first || f[j] >= c.first + c.rigid + c.soft) return false;
            bool pin = !gpu && Fold(points[f[0]],points[f[1]],points[f[2]]);
            for (unsigned j = 0; j < 3; ++j) {
                Index a = f[j], b = f[(j+1)%3];
                if (a > b) std::swap(a,b);
                sides.push_back({(unsigned(a)<<16) | b, start+j, f[(j+2)%3], part, pin});
            }
        }
    }
    if (sides.size() != end) return false;
    // Some overlapping cuffs have *two* faces on one copy of a split edge.
    // Pin edges between duplicated positions even when index adjacency
    // alone would allow them to round over.
    std::vector<Index> order(n);
    std::vector<uint8_t> seam(n);
    for (unsigned i = 0; i < n; ++i) order[i] = Index(i);
    auto compare = [&](Index a, Index b) { return memcmp(&points[a].p,&points[b].p,sizeof(Point)); };
    std::sort(order.begin(),order.end(),[&](Index a, Index b) { return compare(a,b) < 0; });
    for (unsigned i = 1; i < n; ++i)
        if (!compare(order[i-1],order[i])) seam[order[i-1]] = seam[order[i]] = 1;
    std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) { return a.key < b.key; });
    std::vector<Index> mid(end);
    for (unsigned i = 0, j; i < end; i = j) {
        for (j = i+1; j < end && sides[i].key == sides[j].key; ++j) {}
        Index x = Index(sides[i].key >> 16), y = Index(sides[i].key);
        unsigned id = plan.Size();
        if (id >= UINT16_MAX || x == y) return false;
        for (unsigned k = i; k < j; ++k) mid[sides[k].offset] = Index(id);
        const Vertex& a = points[x];
        const Vertex& b = points[y];
        Point d = b.p - a.p, p = a.normal.Direction(), q = b.normal.Direction();
        float length = Length(d);
        if (!(length > 1e-6f)) return false;
        float u = 0, v = 0, altitude = length;
        Point face{};
        for (unsigned k = i; k < j; ++k) {
            Point f = Cross(d, points[sides[k].opposite].p - a.p);
            if (!(Length(f) > 1e-8f)) return false;
            altitude = sides[k].pin ? 0.f : std::min(altitude, Length(f) / length);
            if (k == i) face = Unit(f);
            // Both faces here use the same directed edge, hence the minus.
            else if (Dot(face, Unit(f)) > -.65f) altitude = 0;
        }
        if (j == i+2 && !(seam[x] && seam[y]) && Dot(p,q) > .45f && a.normal.w == b.normal.w) {
            u = -Dot(d,p) * .125f;
            v =  Dot(d,q) * .125f;
            // Bound even the sum of absolute offsets. Prevent a sliver or
            // opposing tangent planes making a bump when the wrist bends.
            float cap = std::min(.18f, std::min(.12f * length, .19f * altitude));
            float scale = cap / std::max(cap, std::abs(u) + std::abs(v) + 1e-9f);
            u *= scale;
            v *= scale;
        }
        if (gpu) {
            Vertex m{};
            m.p = (a.p + b.p) * .5f + (p*u + q*v);
            m.normal = Bisect(a.normal, b.normal);
            m.tangent = Bisect(a.tangent, b.tangent);
            for (int k = 0; k < 2; ++k) {
                if (a.uv[k] > 0x3c00 || b.uv[k] > 0x3c00) return false;
                m.uv[k] = AverageUV(a.uv[k], b.uv[k]);
            }
            if (!Merge(m, a, b, chunks[sides[i].chunk])) return false;
            plan.legs.push_back(m);
        } else {
            if (y*words > UINT16_MAX) return false;
            plan.edges.push_back({uint16_t(x*words), uint16_t(y*words), int16_t(u*65536), int16_t(v*65536),
                {(UV(a.uv[0])+UV(b.uv[0]))*.5f, (UV(a.uv[1])+UV(b.uv[1]))*.5f}});
        }
    }
    if (!gpu) {
        // Group constrained edges so they need no normal arithmetic and
        // incur no branch inside the per-picture loops. Keep vertex locality.
        std::vector<Index> remap(plan.edges.size());
        std::vector<Edge> sorted;
        sorted.reserve(plan.edges.size());
        for (bool flat : {true,false}) {
            for (unsigned k = 0; k < plan.edges.size(); ++k) {
                auto& e = plan.edges[k];
                if (flat == (!e.u && !e.v)) {
                    remap[k] = Index(n+sorted.size());
                    sorted.push_back(e);
                }
            }
            if (flat) plan.flat = unsigned(sorted.size());
        }
        for (auto& index : mid) index = remap[index-n];
        plan.edges.swap(sorted);
    }
    for (unsigned i = 0; i < end; i += 3) {
        Index a = indices[i], b = indices[i+1], c = indices[i+2], x = mid[i], y = mid[i+1], z = mid[i+2];
        Index children[] = {a,x,z, x,b,y, z,y,c, x,y,z};
        memcpy(&plan.indices[end + i*4], children, sizeof children);
    }
    return true;
}

// Write sequentially into the unused tail of this picture's DISCARD lock.
// The first 16-byte store overlaps tangent by four bytes, overwritten next.
// No reads from the mapping, including when it is write-combined.
template<bool curve>
__declspec(noinline) void Emit(const Edge* begin, const Edge* end, const Posed* in, Posed* __restrict out) {
    const __m128 half = _mm_set1_ps(.5f), scale = _mm_set1_ps(1.f / (65536 * 255));
    for (; begin != end; ++begin) {
        const Edge& e = *begin;
        const Posed& a = At<Posed>(in,4*e.a);
        const Posed& b = At<Posed>(in,4*e.b);
        __m128i ta = _mm_loadl_epi64((const __m128i*)&a.tangent);
        __m128i tb = _mm_loadl_epi64((const __m128i*)&b.tangent);
        __m128 center = _mm_mul_ps(half, _mm_add_ps(_mm_loadu_ps(&a.p.x), _mm_loadu_ps(&b.p.x)));
        if constexpr (curve) {
            __m128i ab = _mm_unpacklo_epi8(ta,tb);
            __m128i n = _mm_unpackhi_epi8(ab,_mm_setzero_si128());
            n = _mm_sub_epi16(_mm_add_epi16(n,n),_mm_set1_epi16(255));
            int weights;
            memcpy(&weights, &e.u, 4);
            __m128 delta = _mm_cvtepi32_ps(_mm_madd_epi16(n, _mm_set1_epi32(weights)));
            center = _mm_add_ps(center, _mm_mul_ps(scale, delta));
        }
        _mm_storeu_ps(&out->p.x, center);
        __m128i dirs = _mm_avg_epu8(ta,tb);
        if constexpr (!curve) {
            // Only constrained edges can have opposite handedness.
            const __m128i sign = _mm_set_epi32(0,0,int(0xff000000u),0);
            dirs = _mm_or_si128(_mm_and_si128(ta,sign), _mm_andnot_si128(sign,dirs));
        }
        // CPU factory declares three pairs but this asset contains only UV0.
        _mm_storeu_si128((__m128i*)&out->tangent, _mm_unpacklo_epi64(dirs,_mm_loadl_epi64((const __m128i*)e.uv)));
        _mm_storeu_si128((__m128i*)(out->uv+2), _mm_setzero_si128());
        ++out;
    }
}
void Pose(const Plan& plan, const Posed* in, Posed* out) {
    const Edge* start = plan.edges.data();
    Emit<false>(start,start+plan.flat,in,out);
    Emit<true>(start+plan.flat,start+plan.edges.size(),in,out+plan.flat);
}

// Build once before the first upload, while the engine still owns both CPU
// arrays. The plans hold no game pointers. Reloaded packages must match again.
bool Layout(const Model& m, const void* lod) {
    auto sections = At<const Section*>(lod, 0);
    auto chunks = At<const Chunk*>(lod, 12);
    if (!sections || !chunks || At<unsigned>(lod,4) != m.parts || At<unsigned>(lod,16) != m.parts ||
        At<unsigned>(lod,0x84) != m.vertices || At<int>(lod,0xA4) ||
        At<int>(lod,0xAC) != 1 || At<int>(lod,0xB8) != sizeof(Vertex)) return false;
    for (unsigned i = 0, first = 0; i < m.parts; ++i) {
        auto& part = m.part[i];
        auto& c = chunks[i];
        if (sections[i].triangles != part.triangles || sections[i].material != i || sections[i].chunk != i ||
            sections[i].first != first || unsigned(c.first) != part.first || !c.bones || unsigned(c.count) != part.bones ||
            Hash(c.bones, part.bones * 2) != part.palette || c.influences < 1 || c.influences > 4) return false;
        first += 3 * part.triangles;
    }
    return true;
}
bool Build(Plan& plan, const Model& m, const void* lod) {
    auto vb = At<const Vertex*>(lod, 0xB4);
    auto ib = At<const Index*>(lod, 0x4C);
    auto sections = At<const Section*>(lod, 0);
    auto chunks = At<const Chunk*>(lod, 12);
    if (!vb || !ib || !Layout(m,lod) || At<unsigned>(lod,0x50) != 3*m.triangles ||
        At<unsigned>(lod,0xBC) != m.vertices || Hash(vb, m.vertices*sizeof(Vertex)) != m.vb ||
        Hash(ib, 3*m.triangles*sizeof(Index)) != m.ib) return false;
    return Split(plan, vb, m.vertices, ib, m.triangles, sections, m.parts, chunks, &m == &lower);
}

struct Asset {
    const Model& model;
    std::atomic<bool> ready{false};
    std::atomic_flag building{};
    Plan plan;
    void Prepare(const void* lod) {
        if (ready.load() || building.test_and_set()) return;
        try {
            const double start = ub::Now();
            Plan next;
            if (Build(next, model, lod)) {
                plan = std::move(next);
                ready.store(true);
                ub::Log("SmoothArms: %u -> %u vertices, %u -> %u triangles, startup %.2f ms", model.vertices, plan.Size(),
                        model.triangles, model.triangles * 4, (ub::Now() - start)*1e3);
                return;
            }
        } catch (const std::exception&) {
            building.clear();
            static ub::MemoryWarning low; low("SmoothArms"); return;
        }
        building.clear();
        ub::Log("SKIP SmoothArms: unsupported layout or data (%u vertices)", model.vertices);
    }
} arms{upper}, legs{lower};
bool installed;
std::atomic<bool> enabled;
std::atomic<bool> loading{true};

void __fastcall Load(void* mesh, void*) {
    if (installed && loading.load() && At<int>(mesh,0xCC) == 1 && At<void*>(mesh,0xC8)) {
        if (void* lod = *At<void**>(mesh,0xC8)) {
            if (At<unsigned>(lod,0x84) == upper.vertices) arms.Prepare(lod);
            if constexpr (replayLegs) if (At<unsigned>(lod,0x84) == lower.vertices) legs.Prepare(lod);
        }
    }
    ((void(__thiscall*)(void*))0xD28380)(mesh);
}

// The D3D9 RHI owns all lifetimes (managed IB/GPU VB, default-pool double
// buffered CPU VB). 18B7120/18B7380 return the COM pointer plus four. Attach
// validity to the resource, never to a recyclable address or frame counter.
constexpr GUID extension = {0x74b8d9d1, 0x135e, 0x4b26, {0xba,0x8b,0xe5,0xbe,0x2e,0x95,0x3d,0x77}};
template<class T> T* Buffer(void* ref) { return ref ? (T*)((char*)ref - 4) : nullptr; }
uint32_t Tag(IDirect3DResource9* resource) {
    uint32_t tag{};
    DWORD bytes = sizeof tag;
    if (!resource || FAILED(resource->GetPrivateData(extension, &tag, &bytes)) || bytes != sizeof tag) return 0;
    return tag;
}
bool Mark(IDirect3DResource9* resource, uint32_t tag) {
    return SUCCEEDED(resource->SetPrivateData(extension, &tag, sizeof tag, 0));
}
bool D3D() {
    auto rhi = ub::Global<void*>(0x1FF8AF0);
    return rhi && At<uintptr_t>(rhi, 0) == 0x1DBEC20;
}
using CreateIB = void**(__cdecl*)(void**, unsigned, unsigned, void*, int);
using CreateVB = void**(__cdecl*)(void**, unsigned, void*, int);
const auto originalIB = (CreateIB)0x403130;
const auto originalVB = (CreateVB)0x403170;

bool Original(void* array, unsigned bytes, uint32_t fingerprint) {
    auto get = (const void*(__thiscall*)(void*))ub::VT(array, 0);
    auto data = get(array);
    return data && Hash(data, bytes) == fingerprint;
}
// Ask the engine for empty storage. Its usual resource-array Discard follows
// only a successful upload. A failed allocation or lock retries at stock size.
template<class T> bool Fill(T* resource, void* array, const void* data, unsigned bytes, uint32_t tag) {
    if (!resource) return false;
    void* dest = nullptr;
    if (SUCCEEDED(resource->Lock(0, bytes, &dest, 0))) {
        if (dest) memcpy(dest, data, bytes);
        if (SUCCEEDED(resource->Unlock()) && dest && Mark(resource, tag)) {
            ((void(__thiscall*)(void*))ub::VT(array, 8))(array);
            return true;
        }
    }
    resource->Release();
    return false;
}

void** __cdecl Indices(void** out, unsigned stride, unsigned bytes, void* array, int dynamic) {
    if (installed && array && !dynamic && stride == 2) for (auto asset : {&arms, &legs}) {
        if (bytes != asset->model.triangles*6 || !asset->ready.load() || !D3D() || !Original(array, bytes, asset->model.ib)) continue;
        originalIB(out, stride, bytes*5, nullptr, 0);
        if (Fill(Buffer<IDirect3DIndexBuffer9>(*out), array, asset->plan.indices.data(), bytes*5, asset->model.ib)) return out;
        *out = nullptr;
        ub::Log("SKIP SmoothArms: IB upload failed");
    }
    return originalIB(out, stride, bytes, array, dynamic);
}
void** __cdecl StaticVertices(void** out, unsigned bytes, void* array, int dynamic) {
    if (installed && array && !dynamic && bytes == lower.vertices*sizeof(Vertex) && legs.ready.load() &&
        D3D() && Original(array, bytes, lower.vb)) {
        originalVB(out, legs.plan.Bytes(), nullptr, 0);
        if (Fill(Buffer<IDirect3DVertexBuffer9>(*out), array, legs.plan.legs.data(), legs.plan.Bytes(), lower.vb)) return out;
        *out = nullptr;
        ub::Log("SKIP SmoothArms: leg upload failed");
    }
    return originalVB(out, bytes, array, dynamic);
}
constexpr uint32_t pending = 1;
constexpr unsigned armBytes = upper.vertices * sizeof(Posed);
void** __cdecl DynamicVertices(void** out, unsigned bytes, void* array, const void* lod) {
    if (installed && !array && bytes == armBytes && arms.ready.load() && D3D() && lod && Layout(upper,lod) &&
        At<unsigned>(lod,0xBC) == upper.vertices && At<void*>(lod,0xB4) &&
        Hash(At<void*>(lod,0xB4), upper.vertices*sizeof(Vertex)) == upper.vb) {
        originalVB(out, arms.plan.Bytes(), nullptr, 1);
        auto vb = Buffer<IDirect3DVertexBuffer9>(*out);
        if (vb && Mark(vb, pending)) return out;
        if (vb) vb->Release();
        *out = nullptr;
        ub::Log("SKIP SmoothArms: arm VB allocation failed");
    }
    return originalVB(out, bytes, array, 1);
}

// After all skinning, including the four roll morphs. Only take over a verified
// expanded DISCARD buffer. Both the untouched path and ours flip it at 1091251.
bool Upload(IDirect3DVertexBuffer9* vb, const Posed* src, const Plan& plan, bool active) {
    uint32_t state = Tag(vb);
    if (state != pending && state != upper.vb) return false;
    if (!active || !src) {
        if (state != pending && !Mark(vb, pending)) vb->FreePrivateData(extension);
        return false;
    }
    D3DVERTEXBUFFER_DESC desc{};
    void* dest = nullptr;
    if (SUCCEEDED(vb->GetDesc(&desc)) && desc.Size == plan.Bytes() && (desc.Usage & D3DUSAGE_DYNAMIC) &&
        SUCCEEDED(vb->Lock(0, desc.Size, &dest, D3DLOCK_DISCARD))) {
        if (dest) {
            memcpy(dest, src, armBytes);
            Pose(plan, src, (Posed*)dest + upper.vertices);
        }
        if (SUCCEEDED(vb->Unlock()) && dest) {
            if (state == pending) Mark(vb, upper.vb);
            return true;
        }
    }
    vb->FreePrivateData(extension);
    return false;
}
int __fastcall UploadFrame(const char* frame) {
    if (!installed || !arms.ready.load() || !D3D()) return 0;
    auto ref = At<void*>(At<void*>(frame, 0x18), 0x14);
    return Upload(Buffer<IDirect3DVertexBuffer9>(ref), At<const Posed*>(frame,0x88), arms.plan, enabled.load());
}
void* stockUpload;
const uintptr_t flip = 0x1091251;
__declspec(naked) void UploadHere() {
    __asm {
        cmp esi, armBytes
        jne stock
        mov ecx, esp
        call UploadFrame
        test eax, eax
        jz stock
        jmp dword ptr [flip]
    stock:
        jmp dword ptr [stockUpload]
    }
}

// Latch the switch around the main renderer. The earlier scene captures
// inside it (CE811B) and all stand-alone captures keep the stock prefix.
bool picture;
void* render;
// Look up both tags once per body per main scene. In particular a failed
// tag lookup cannot give a later light a different mesh from the depth pass.
struct Selection {
    const void *object, *vb, *ib;
    bool use;
    bool Accept(const Model& m, const void* lod, void* obj, void* vertex, void* index) {
        if (!object) {
            object = obj;
            vb = vertex;
            ib = index;
            use = Layout(m,lod) && Tag(Buffer<IDirect3DVertexBuffer9>(vertex)) == m.vb &&
                  Tag(Buffer<IDirect3DIndexBuffer9>(index)) == m.ib;
        }
        return use && object == obj && vertex == vb && index == ib;
    }
} armSelection{}, legSelection{};
void __cdecl BeginPicture() {
    armSelection = {};
    legSelection = {};
    picture = installed && enabled.load();
}
__declspec(naked) void MainScene() {
    __asm {
        movzx eax, byte ptr [picture]
        push eax
        call BeginPicture
        call dword ptr [render]
        pop ecx
        mov byte ptr [picture], cl
        ret
    }
}
void __fastcall Captures(void* renderer, void*) {
    bool saved = picture;
    picture = false;
    ((void(__thiscall*)(void*))0xCE4850)(renderer);
    picture = saved;
}

void __fastcall Adjust(void* mesh, void* proxy) {
    const unsigned maxIndex = At<unsigned>(mesh,0xBC);
    if (maxIndex != upper.vertices-1 && (!replayLegs || maxIndex != lower.vertices-1)) return;
    const bool cpu = maxIndex == upper.vertices-1;
    const Asset& asset = cpu ? arms : legs;
    const Model& model = asset.model;
    if (!asset.ready.load() || !D3D()) return;
    auto object = At<void*>(proxy,0x8C);
    auto skeletal = At<void*>(proxy,0x88);
    if (!object || !skeletal || At<int>(skeletal,0xCC) != 1 ||
        At<uintptr_t>(object,0) != (cpu ? 0x1CBDE00u : 0x1CBDC18u)) return;
    auto lods = At<char**>(skeletal,0xC8);
    auto lod = lods ? *lods : nullptr;
    auto perLod = At<char*>(object,0x34);
    if (!lod || !perLod || At<void*>(mesh,0) != lod + 0x30 || At<unsigned>(lod,4) != model.parts ||
        At<unsigned>(lod,16) != model.parts || At<unsigned>(lod,0x84) != model.vertices) return;
    unsigned first = At<unsigned>(mesh,0xB0), start = 0, part = 0;
    for (; part < model.parts && start < first; ++part) start += 3 * model.part[part].triangles;
    if (part == model.parts || start != first || At<unsigned>(mesh,0xB4) != model.part[part].triangles ||
        At<unsigned>(mesh,0xB8) != model.part[part].first) return;
    void* ref;
    if (cpu) {
        unsigned which = At<unsigned>(perLod,0x4C0);
        if (which > 1 || At<void*>(mesh,4) != perLod + which*0x240) return;
        ref = At<void*>(perLod, 0x494 + which*0x20);
    } else {
        auto factories = At<void**>(perLod,0x228);
        if (!factories || At<unsigned>(perLod,0x22C) != model.parts || At<void*>(mesh,4) != factories[part]) return;
        ref = At<void*>(lod,0x9C);
    }
    auto& selected = cpu ? armSelection : legSelection;
    if (!selected.Accept(model,lod,object,ref,At<void*>(lod,0x44))) return;
    At<unsigned>(mesh,0xB0) = model.triangles*3 + first*4;
    At<unsigned>(mesh,0xB4) *= 4;
    At<unsigned>(mesh,0xBC) = asset.plan.Size()-1;
}

// ESI = proxy, ESP+50h = stack-local mesh element, before the character
// lighting hook records its range at D2B023. No persistent factory edits.
void* stockSection;
__declspec(naked) void SectionHere() {
    __asm {
        cmp byte ptr [picture], 0
        je stock
        lea ecx, [esp+50h]
        mov edx, esi
        call Adjust
    stock:
        jmp dword ptr [stockSection]
    }
}

bool Early() {
    enabled.store(ub::CfgBool("Graphics", "SmoothArms", true));
    static constexpr struct { uintptr_t address; unsigned length, hash; } spans[] = {
        {0xD2ADB0,0x273,0xDB464823}, {0x1091210,0x48,0xF42F1845}, {0x108BE1C,0x18,0xDC935F12},
        {0x18B7260,0x8A,0x1254CBB4}, {0x18B7120,0x13C,0xE80D44BF}, {0x18B7380,0x130,0x1AA40479},
        {0x108AE80,0x1E,0xED83A935}, {0x1085460,0x5F,0x36B86630}, {0xCE80D0,0x50,0x8CF98E9A}
    };
    for (auto s : spans) if (Hash((const void*)s.address,s.length) != s.hash) {
        ub::Log("SKIP SmoothArms: unexpected bytes at %08X", unsigned(s.address));
        return false;
    }
    // The dynamic allocator has ESI = LOD. Replace its constant last
    // argument (push 1) with push esi / nop so reloads can verify the source.
    // Our wrapper supplies the original constant on every path.
    uint8_t dynamic[] = {0x56,0x90,0x6A,0,0x8D,0x44,0x24,0x20,0x57,0x50,0xE8,0,0,0,0};
    uintptr_t rel = uintptr_t(DynamicVertices) - 0x108BE34;
    memcpy(dynamic+11,&rel,4);
    installed = ub::HookFn(0xCE80D0, (void*)MainScene, &render, "\xB8\x01\x00\x00\x00", 5, "arm scene") &&
        ub::PatchCall(0xCE811B, 0xCE4850, (void*)Captures, "arm captures") &&
        ub::HookFn(0xD2AFFA, (void*)SectionHere, &stockSection, "\x8B\x96\x9C\x00\x00\x00", 6, "arm section") &&
        ub::HookFn(0x1091210, (void*)UploadHere, &stockUpload, "\x8B\x54\x24\x18\x8B\x42\x14", 7, "arm skin upload") &&
        ub::PatchCall(0xEDE4EE, 0x403130, (void*)Indices, "arm indices") &&
        (!replayLegs || ub::PatchCall(0xD281A1, 0x403170, (void*)StaticVertices, "leg vertices")) &&
        ub::PatchBytes(0x108BE25, dynamic, "\x6A\x01\x6A\x00\x8D\x44\x24\x20\x57\x50\xE8\x3C\x73\x37\xFF", 15, "arm vertices") &&
        ub::PatchCall(0xD311A1, 0xD28380, (void*)Load, "arm mesh");
    return installed;
}
void Ready() {
    // The stock 1P package loads before the first engine tick. Never pay
    // for building a plan during play, even with a different package order.
    loading.store(false);
    if (!arms.ready.load()) ub::Log("SKIP SmoothArms: no matching arms during startup");
    ub::RegisterMenuSetting("Graphics", "SmoothArms", [](const char* value) {
        enabled.store(atoi(value) != 0);
        ub::Log("SmoothArms: live %d", int(enabled.load()));
    });
    ub::Log("SmoothArms: %d", int(enabled.load()));
}
} // namespace
UB_MODULE(smoothArms, "SmoothArms", Early, Ready, nullptr, nullptr);
