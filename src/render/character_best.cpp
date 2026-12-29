// Shipped DXT1 mip chains for matching character UVs. No mutation of a mesh, material,
// streamed resource, sampler state or shadow. The render thread owns all D3D objects.
#include "../core/script.h"
#include "../core/paths.h"
#include "effects.h"
#include "character_light.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <span>
#ifndef UB_BEST_TEST
#include "shaders/character_hair.h"
#endif

namespace {
using namespace ub;
using Bytes = std::span<const uint8_t>;
using Buffer = std::span<uint8_t>;

// A single independent LZO1X block. Validate both ends and every back reference,
// including runs which copy their own output. No game decompressor or external DLL.
bool Expand(Bytes src, Buffer dst) {
    size_t in = 0, out = 0;
    auto literals = [&](size_t n) {
        if (n > src.size() - in || n > dst.size() - out) return false;
        memcpy(dst.data() + out, src.data() + in, n);
        in += n;
        out += n;
        return true;
    };
    auto extended = [&](unsigned code, size_t& length, unsigned bits) {
        unsigned mask = (1u << bits) - 1;
        length = code & mask;
        if (length) return true;
        length = mask;
        while (in < src.size() && length < dst.size()) {
            uint8_t x = src[in++];
            length += x ? x : 255;
            if (x) return true;
        }
        return false;
    };
    unsigned prior = 0;
    if (!src.empty() && src[0] > 17) {
        prior = src[in++] - 17;
        if (!literals(prior)) return false;
    }
    while (in < src.size()) {
        unsigned code = src[in++];
        size_t count, back;
        if (code < 16 && !prior) {
            if (!extended(code, count, 4) || !literals(count + 3)) return false;
            prior = 4;
            continue;
        }
        if (code < 16 || code >= 64) {
            if (in == src.size()) return false;
            if (code < 16) {
                count = prior >= 4 ? 3 : 2;
                back = (count == 3 ? 2049 : 1) + (code >> 2) + 4 * src[in++];
            } else {
                count = 1 + (code >> 5);
                back = 1 + ((code >> 2) & 7) + 8 * src[in++];
            }
            prior = code & 3;
        } else {
            if (!extended(code, count, code >= 32 ? 5 : 3) || src.size() - in < 2) return false;
            count += 2;
            unsigned word = src[in] + 256 * src[in + 1];
            in += 2;
            prior = word & 3;
            back = word >> 2;
            if (code >= 32) {
                ++back;
            } else {
                if (code & 8) back += 16384;
                if (!back) return code == 17 && !word && in == src.size() && out == dst.size();
                back += 16384;
            }
        }
        if (back > out || count > dst.size() - out) return false;
        if (back >= count) memcpy(dst.data() + out, dst.data() + out - back, count);
        else for (size_t i = out; i < out + count; ++i) dst[i] = dst[i - back];
        out += count;
        if (!literals(prior)) return false;
    }
    return false;
}

uint32_t Word(Bytes s, size_t offset) {
    uint32_t value;
    memcpy(&value, s.data() + offset, sizeof value);
    return value;
}
constexpr uint32_t kTag = 0x9E2A83C1;
bool Unpack(Bytes src, Buffer dst) {
    if (src.size() < 16 || Word(src, 0) != kTag || Word(src, 12) != dst.size()) return false;
    const unsigned block = Word(src, 4);
    if (block != 131072 && block != 32768) return false;
    size_t blocks = (dst.size() + block - 1) / block;
    size_t pos = 16 + 8 * blocks;
    if (pos > src.size() || Word(src, 8) != src.size() - pos) return false;
    for (size_t i = 0; i < blocks; ++i) {
        unsigned packed = Word(src, 16 + 8*i), size = Word(src, 20 + 8*i);
        if (size != std::min<size_t>(dst.size(), block) || !packed || packed > src.size() - pos) return false;
        if (size == packed) memcpy(dst.data(), src.data() + pos, size);
        else if (!Expand(src.subspan(pos, packed), dst.first(size))) return false;
        pos += packed;
        dst = dst.subspan(size);
    }
    return pos == src.size() && dst.empty();
}

uint32_t Checksum(Bytes s) {
    static constexpr auto table = [] {
        std::array<uint32_t,256> t{};
        for (uint32_t i = 0; i < t.size(); ++i) {
            uint32_t x = i;
            for (int j = 0; j < 8; ++j) x = (x >> 1) ^ ((x & 1) ? 0xEDB88320u : 0);
            t[i] = x;
        }
        return t;
    }();
    uint32_t sum = ~0u;
    for (auto x : s) sum = (sum >> 8) ^ table[(sum ^ x) & 255];
    return ~sum;
}

struct Map {
    const char* original;
    const wchar_t* package;
    unsigned fileSize, offset, length, crc;
    unsigned oldSide, side, group;
    bool normal;
};
// PC 536/43. Each offset points at the first FByteBulkData header in the standalone
// package. CRC32 covers every header, compressed block and dimension in that chain.
// The original owner remains the authority for sRGB, sampling, SH and streaming.
constexpr wchar_t kFaith[] = L"CH_Faith_Cinematic.upk";
constexpr Map maps[] = {
    {"CH_TKY_Crim_Fixer.Asia_Fixer_Face_C_shaded", kFaith, 24023530, 8137831, 306053, 0xED1AE79A, 512,1024,3,false},
    {"CH_TKY_Crim_Fixer.Asia_Fixer_Upper_C_shaded",kFaith, 24023530,20137196, 378039, 0x667358B3, 512,1024,3,false},
    {"CH_TKY_Crim_Fixer.Asia_Fixer_Lower_C_shaded",kFaith, 24023530,13575832, 509952, 0x45792E70, 512,1024,3,false},
    {"CH_TKY_Crim_Fixer.Faith_Body_N",            kFaith, 24023530, 8444208,1517275, 0x8591ABF7, 512,2048,1,true},
    {"CH_TKY_Crim_Fixer.Asia_Fixer_Upper_N",      kFaith, 24023530,20545704,1812318, 0xD213EA97, 512,2048,1,true},
    {"CH_TKY_Crim_Fixer.Asia_Fixer_Lower_N",      kFaith, 24023530,14216276,2306264, 0x15FD7E36, 512,2048,0,true},
    {"CH_TKY_Crim_Fixer.Faith_Body_S",            kFaith, 24023530, 9961663,1044022, 0xAA80D0A5, 512,2048,5,false},
    {"CH_TKY_Crim_Fixer.Asia_Fixer_Upper_S",      kFaith, 24023530,22358202,1665328, 0x9FEDFC11, 512,2048,5,false},
    {"CH_TKY_Crim_Fixer.Asia_Fixer_Lower_S",      kFaith, 24023530,16522720,1906251, 0x9CAC87E7, 512,2048,5,false},
    {"CH_Celeste.Celeste_Merged_S", L"CH_Celeste.upk", 10491797,8892607,1514612,0x7F2D74FF,1024,2048,5,false},
    {"CH_TKY_Cop_Pursuit.T_CopPursuit01_S", L"CH_TKY_Cop_Pursuit_V2.upk",13537243,4677940,1436131,0x801D431E,1024,2048,0,false},
    {nullptr,kFaith,24023530,6381407,402117,0xE1B2402E,0,1024,0,true},
    {nullptr,kFaith,24023530,6783704,160990,0xABD6A60E,0,1024,0,false},
};
constexpr unsigned kChains=unsigned(std::size(maps));
constexpr unsigned kCount=kChains-2; // The last pair is local to the hair pass.
unsigned LevelBytes(unsigned side) { return std::max(8u, side * side / 2); }
unsigned ChainBytes(unsigned side) {
    unsigned bytes = 0;
    for (; side; side >>= 1) bytes += LevelBytes(side);
    return bytes;
}

bool Decode(const Map& m, Bytes src, Buffer dst) {
    if (src.size() != m.length || Checksum(src) != m.crc) return false;
    unsigned offset = m.offset;
    for (unsigned side = m.side; side; side >>= 1) {
        unsigned n = LevelBytes(side);
        if (src.size() < 24 || dst.size() < n || Word(src, 0) != 16 ||
            Word(src, 4) != n || Word(src, 12) != offset + 16) return false;
        unsigned size = Word(src, 8);
        if (size > src.size() - 24 || Word(src, 16 + size) != std::max(4u, side) ||
            Word(src, 20 + size) != std::max(4u, side) || !Unpack(src.subspan(16, size), dst.first(n))) return false;
        src = src.subspan(24 + size);
        dst = dst.subspan(n);
        offset += 24 + size;
    }
    return src.empty() && dst.empty();
}

using Pixels = std::unique_ptr<uint8_t[]>;
Pixels ReadMap(const wchar_t* folder, const Map& m) {
    paths::Path path;
    if (_snwprintf_s(path, _TRUNCATE, L"%ls%ls", folder, m.package) < 0) return {};
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"rb")) return {};
    uint32_t header[2]{};
    Pixels packed(new(std::nothrow) uint8_t[m.length]);
    bool ok = packed && fread(header, 1, 8, f) == 8 && header[0] == kTag &&
        header[1] == (536 | 43 << 16) && !fseek(f, 0, SEEK_END) && ftell(f) == long(m.fileSize) &&
        !fseek(f, long(m.offset), SEEK_SET) && fread(packed.get(), 1, m.length, f) == m.length;
    fclose(f);
    if (!ok) return {};
    unsigned size = ChainBytes(m.side);
    Pixels raw(new(std::nothrow) uint8_t[size]);
    if (!raw || !Decode(m, {packed.get(),m.length}, {raw.get(),size})) return {};
    return raw;
}

// The neck is split across two islands of the HEAD colour map. Some edge
// texels in the cinematic atlas are blended with black padding. Read the
// corresponding vertex pairs from the player's skinned mesh, never a pose.
struct Colour565 {
    float r, g, b;
    Colour565 operator+(Colour565 v) const { return {r+v.r, g+v.g, b+v.b}; }
    Colour565 operator*(float w) const { return {r*w, g*w, b*w}; }
};
Colour565 Mix(Colour565 a, Colour565 b, float f) { return a*(1-f) + b*f; }
struct Block {
    uint16_t hi, lo;
    unsigned codes;
    static Colour565 Colour(unsigned c) {
        return {float(c >> 11), float((c >> 5) & 63), float(c & 31)};
    }
    static uint16_t Pack(Colour565 c) {
        return uint16_t((int(c.r+.5f)<<11) | (int(c.g+.5f)<<5) | int(c.b+.5f));
    }
    Colour565 AtIndex(unsigned i) const {
        unsigned k = (codes >> (2*i)) & 3;
        if (k < 2) return Colour(k ? lo : hi);
        if (hi <= lo) return k == 3 ? Colour565{} : Mix(Colour(hi), Colour(lo), .5f);
        return Mix(Colour(hi), Colour(lo), (k-1)/3.f);
    }
    // Skin blocks have little hue variation. Fit their principal light/dark
    // axis and pick the nearest of the four RGB565 palette entries.
    void Fit(const Colour565 (&pixels)[16]) {
        auto y = [](Colour565 c) { return c.r + c.g + c.b; };
        Colour565 a=pixels[0], b=a;
        for (auto c : pixels) {
            if (y(c)>y(a)) a=c;
            if (y(c)<y(b)) b=c;
        }
        hi=Pack(a); lo=Pack(b);
        if (hi<lo) std::swap(hi,lo);
        codes=0;
        if (hi==lo) return;
        a=Colour(hi); b=Colour(lo);
        Colour565 axis=b+a*(-1);
        auto dot = [axis](Colour565 c) { return c.r*axis.r + c.g*axis.g*.25f + c.b*axis.b; };
        float scale=3/dot(axis);
        for (unsigned i=0;i<16;++i) {
            float f=dot(pixels[i]+a*(-1))*scale;
            unsigned code=f<.5f ? 0 : f<1.5f ? 2 : f<2.5f ? 3 : 1;
            codes |= code << (i*2);
        }
    }
};
static_assert(sizeof(Block)==8);
struct UV { float x,y; };
struct Link { UV a,b; };
constexpr unsigned kPairs[][2] = {
    {1812,1313},{3760,2861},{3678,2862},{3673,2873},{3675,2867},{3680,2865},{3669,2868},
    {3671,2875},{3682,2877},{1739,1312},{1235,796},{1237,797},{2679,1831},{2665,1832},
    {2666,1823},{2677,1820},{2669,1821},{2670,1828},{2675,1817},{2762,1815},{1311,798}
};
using Neck = std::array<Link,std::size(kPairs)>;
bool ReadNeck(const wchar_t* folder, Neck& line) {
    paths::Path path;
    if (_snwprintf_s(path, _TRUNCATE, L"%lsCH_TKY_Crim_Fixer.upk", folder)<0) return false;
    constexpr size_t bytes=12001*32;
    Pixels vb(new(std::nothrow) uint8_t[bytes]);
    FILE* f=nullptr;
    if (!vb || _wfopen_s(&f,path,L"rb")) return false;
    bool ok=!fseek(f,0,SEEK_END) && ftell(f)==8155273 && !fseek(f,1480647,SEEK_SET) &&
            fread(vb.get(),1,bytes,f)==bytes;
    fclose(f);
    if (!ok || Checksum({vb.get(),bytes})!=0xFAAB70C8) return false;
    // Only positive normal binary16 values occur in this strip.
    auto half=[](unsigned h) { return float(1024+(h&1023)) / float(1u << (25-(h>>10))); };
    for (unsigned i=0;i<line.size();++i) {
        for (int j=0;j<2;++j) {
            unsigned pair=Word({vb.get(),bytes},32*kPairs[i][j]+28);
            unsigned x=pair&65535,y=pair>>16;
            if (x<0x3400 || x>=0x3A00 || y<0x3A00 || y>=0x3C00) return false;
            UV& p=j ? line[i].b : line[i].a;
            p={half(x),half(y)};
            if (i && p.x<=(j ? line[i-1].b : line[i-1].a).x) return false;
        }
    }
    return true;
}
void PadNeck(Block* blocks, int side, const Neck& line) {
    auto colour=[&](int x,int y) {
        return blocks[(y/4)*(side/4)+x/4].AtIndex((y%4)*4+x%4);
    };
    auto sample=[&](UV p,int dir) {
        float x=p.x*side-.5f, y=p.y*side-.5f+dir*(side==1024 ? 2.f : 1.5f);
        int u=int(x),v=int(y);
        return Mix(Mix(colour(u,v),colour(u+1,v),x-u),
                   Mix(colour(u,v+1),colour(u+1,v+1),x-u),y-v);
    };
    // Plan both sides before editing any source block. Blend from the same
    // interior colour on the boundary, taper into the original over two texels.
    struct Column { Colour565 target; float edge; };
    Column strip[2][1024]{};
    for (int j=0;j<2;++j) for (unsigned i=1;i<line.size();++i) {
        auto left=line[i-1],right=line[i];
        auto a=j ? left.b : left.a, b=j ? right.b : right.a;
        for (int x=int(side*a.x);x<int(side*b.x);++x) {
            float f=std::clamp(((x+.5f)/side-a.x)/(b.x-a.x),0.f,1.f);
            auto along=[f](UV u,UV v) { return UV{u.x+(v.x-u.x)*f,u.y+(v.y-u.y)*f}; };
            UV top=along(left.a,right.a), bottom=along(left.b,right.b);
            strip[j][x]={Mix(sample(top,-1),sample(bottom,1),.5f),(j ? bottom.y : top.y)*side};
        }
    }
    for (int j=0;j<2;++j) for (int x=side/4;x<3*side/4;x+=4) {
        for (int y=side*3/4;y<side;y+=4) {
            Colour565 pixels[16];
            bool touched=false;
            for (int i=0;i<16;++i) {
                int u=x+i%4,v=y+i/4;
                auto c=strip[j][u];
                float d=(v+.5f-c.edge)*(j ? 1.f : -1.f);
                float weight=d < -4.f ? 0.f : std::clamp((3.f-d)*.5f,0.f,1.f);
                pixels[i]=Mix(colour(u,v),c.target,weight);
                touched |= weight>0;
            }
            if (touched) blocks[(y/4)*(side/4)+x/4].Fit(pixels);
        }
    }
}


// All disk access and decoding occur at engine startup, a settings change or
// resource recreation. No file access, waiting, allocation or hashing at bind.
struct Batch { Pixels pixels[kChains]; };
std::atomic<Batch*> pending;
std::atomic<bool> reload;
bool enabled;
bool HaveSpace() {
    MEMORYSTATUSEX mem{sizeof mem};
    return GlobalMemoryStatusEx(&mem) && mem.ullAvailVirtual >= (UINT64_C(1100) << 20);
}
void Prepare() {
    if (!enabled || !HaveSpace()) {
        if (enabled) Log("CharacterModels: low free address space, using originals");
        return;
    }
    paths::Path folder;
    if (!paths::Beside(folder, nullptr, L"TdGame\\CookedPC\\Characters\\", 2)) {
        Log("CharacterModels: package path unavailable, using originals"); return;
    }
    double begin = Now();
    auto batch = new(std::nothrow) Batch;
    if (!batch) { Log("CharacterModels: no staging memory"); return; }
    unsigned count = 0;
    for (unsigned i = 0; i < kChains; ++i) {
        batch->pixels[i] = ReadMap(folder, maps[i]);
        if (i==0 && batch->pixels[0]) {
            Neck line;
            if (ReadNeck(folder,line)) {
                auto blocks=reinterpret_cast<Block*>(batch->pixels[0].get());
                PadNeck(blocks,1024,line);
                PadNeck(blocks+256*256,512,line);
            } else batch->pixels[0].reset();
        }
        if (batch->pixels[i]) ++count;
        else Log("CharacterModels: package missing or different, keeping %s", i<kCount ? maps[i].original : "original hair");
    }
    Log("CharacterModels: %u/%u verified chains in %.1f ms", count, kChains, (Now() - begin)*1000);
    delete pending.exchange(batch);
}

IDirect3DTexture9* Upload(IDirect3DDevice9* d, unsigned side, const uint8_t* data) {
    IDirect3DTexture9 *stage = nullptr, *gpu = nullptr;
    if (FAILED(d->CreateTexture(side, side, 0, 0, D3DFMT_DXT1, D3DPOOL_SYSTEMMEM, &stage, nullptr))) return nullptr;
    bool ok = true;
    for (unsigned level = 0, s = side; s; ++level, s >>= 1) {
        D3DLOCKED_RECT lock{};
        if (FAILED(stage->LockRect(level, &lock, nullptr, 0))) { ok = false; break; }
        unsigned rows = std::max(1u, s/4), pitch = 8*rows;
        ok = lock.pBits && lock.Pitch >= int(pitch);
        if (ok) {
            for (unsigned y = 0; y < rows; ++y)
                memcpy(static_cast<uint8_t*>(lock.pBits) + y * lock.Pitch, data + y * pitch, pitch);
            data += LevelBytes(s);
        }
        if (FAILED(stage->UnlockRect(level)) || !ok) { ok = false; break; }
    }
    if (ok && SUCCEEDED(d->CreateTexture(side, side, 0, 0, D3DFMT_DXT1, D3DPOOL_DEFAULT, &gpu, nullptr))) {
        if (FAILED(d->UpdateTexture(stage, gpu))) { gpu->Release(); gpu = nullptr; }
    }
    stage->Release();
    return gpu;
}

// The game thread publishes a completed batch. Consume it at a scene boundary,
// never halfway through a character or while drawing a nested enlarged mirror.
std::atomic<bool> wanted;
bool active, installed;
IDirect3DDevice9* device;
IDirect3DTexture9* textures[kChains];
IDirect3DPixelShader9* hair;
// The game's two hair programs once their bytecode was verified. The held
// references keep a freed shader's address from being reused for another one.
IDirect3DPixelShader9* hairPS;
IDirect3DVertexShader9* hairVS;
// The same two mesh ranges also run with a different pixel program every frame.
IDirect3DPixelShader9* otherPS;
struct OwnerFields {
    // Snapshot only the three fields read by character_light.cpp. Do not retain a
    // UObject or look one up after streaming, garbage collection or a device reset.
    alignas(4) uint8_t fields[0x94];
    bool known;
    void Record(const void* obj) {
        At<unsigned>(fields,0x3C) = At<unsigned>(obj,0x3C);
        fields[0x90] = At<uint8_t>(obj,0x90);
        fields[0x92] = At<uint8_t>(obj,0x92);
        known = true;
    }
} owners[kCount];
void Register(unsigned i) {
    if (textures[i] && owners[i].known)
        character::TextureCreated(textures[i], owners[i].fields, maps[i].original, 5);
}

void Release() {
    if (hair) { hair->Release(); hair=nullptr; }
    if (hairPS) { hairPS->Release(); hairPS=nullptr; }
    if (hairVS) { hairVS->Release(); hairVS=nullptr; }
    if (otherPS) { otherPS->Release(); otherPS=nullptr; }
    for (unsigned i=0;i<kChains;++i) {
        auto& t=textures[i];
        if (!t) continue;
        if (i<kCount) character::TextureDestroyed(t);
        t->Release();
        t = nullptr;
    }
    active = false;
    device = nullptr;
}
void Reset() {
    if (active) reload.store(true);
    Release();
}
bool WantChange() {
    return wanted.load(std::memory_order_relaxed) ? pending.load() != nullptr : active;
}
void Apply(const PostSceneContext& ctx) {
    std::unique_ptr<Batch> batch(pending.exchange(nullptr));
    Release();
    if (!wanted.load() || !batch || !HaveSpace()) return;
    device = ctx.dev;
    unsigned size = 0;
    for (unsigned i = 0; i < kChains; ++i) {
        if (!batch->pixels[i]) continue;
        textures[i] = Upload(device, maps[i].side, batch->pixels[i].get());
        batch->pixels[i].reset();
        if (!textures[i]) { Log("CharacterModels: upload failed, keeping %s", i<kCount ? maps[i].original : "original hair"); continue; }
        if (i<kCount) Register(i);
        size += ChainBytes(maps[i].side);
    }
#ifndef UB_BEST_TEST
    if (textures[kCount] && textures[kCount+1] &&
        FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(g_sh_character_hair),&hair)))
        Log("CharacterModels: hair shader unavailable");
#endif
    active = size != 0;
    Log("CharacterModels: %u KiB of DXT1 in video memory", size >> 10);
}

// Keys live exactly as long as the game's FD3D9Texture2D. Old and new versions
// may coexist during a mip change. A full bucket leaves the incoming texture alone.
struct Binding { void* texture; unsigned index; };
Binding buckets[256][4];
// Count aliases in a small direct-address filter. Only hits need a full
// identity check. Counts survive overlapping old/new streaming identities.
uint16_t candidates[4096];
unsigned Tag(void* t) { return (uintptr_t(t)>>4)&4095; }
auto& Bucket(void* t) { return buckets[((uintptr_t(t) >> 4) * 2654435761u) >> 24]; }
void Forget(void* t) {
    for (auto& b : Bucket(t)) if (b.texture && b.texture == t) { --candidates[Tag(t)]; b = {}; }
}
void Track(void* t, const void* obj, const char* path) {
    Forget(t);
    unsigned width = At<unsigned>(obj,0xC4);
    bool srgb = (At<unsigned>(obj,0x3C) & 1) != 0;
    for (unsigned i = 0; i < kCount; ++i) {
        const Map& m = maps[i];
        if (width != m.oldSide || At<unsigned>(obj,0xC8) != width || srgb == m.normal ||
            At<unsigned>(obj,0xBC) != (width == 512 ? 10u : 11u) ||
            At<uint8_t>(obj,0xD4) != 5 || At<uint8_t>(obj,0x90) != unsigned(m.normal) ||
            At<uint8_t>(obj,0x92) != m.group || _stricmp(path, m.original)) continue;
        for (auto& b : Bucket(t)) if (!b.texture) {
            b = {t,i};
            ++candidates[Tag(t)];
            owners[i].Record(obj);
            Register(i);
            return;
        }
        Log("CharacterModels: full texture bucket, keeping %s", path);
        return;
    }
}

using DestroyFn = void(__fastcall*)(void*, void*);
DestroyFn destroy;
void __fastcall Destroy(void* self, void* edx) {
    Forget(At<void*>(self, 8));
    destroy(self, edx);
}

using CreateFn = void**(__cdecl*)(void**, unsigned, unsigned, unsigned, unsigned, unsigned, void*);
void** __fastcall Create(const void* owner, void*, void** out, unsigned w, unsigned h,
                         unsigned format, unsigned levels, unsigned flags, void* bulk) {
    auto result = CreateFn(0x004031A0)(out, w, h, format, levels, flags, bulk);
    if (!installed || !owner || !result || !*result || format != 5 || w != h || levels < 2 || (flags & 0x106)) return result;
    unsigned width = At<unsigned>(owner,0xC4);
    if (width != 512 && width != 1024) return result;
    void* tex = static_cast<void**>(*result)[-1];
    if (tex && At<uintptr_t>(static_cast<char*>(*result)-12,0) == 0x01DBF59C) {
        char path[160];
        ObjectPath(owner, path, sizeof path);
        Track(tex, owner, path);
    }
    return result;
}

// Both checked calls are cdecl with seven arguments. ESI is the texture
// resource at both sites. Pass its owner separately, preserving the caller's stack.
__declspec(naked) void Created() {
    __asm {
        mov ecx, [esi+30h]
        push dword ptr [esp+1Ch]
        push dword ptr [esp+1Ch]
        push dword ptr [esp+1Ch]
        push dword ptr [esp+1Ch]
        push dword ptr [esp+1Ch]
        push dword ptr [esp+1Ch]
        push dword ptr [esp+1Ch]
        call Create
        ret
    }
}

IDirect3DBaseTexture9* SelectTexture(IDirect3DDevice9* d, IDirect3DBaseTexture9* stock) {
    if (active && d == device && stock) {
        for (auto& b : Bucket(stock)) if (b.texture == stock && textures[b.index]) {
            static bool seen[kCount];
            if (!seen[b.index]) {
                seen[b.index] = true;
                Log("CharacterModels: bound %s at %u", maps[b.index].original, maps[b.index].side);
            }
            return textures[b.index];
        }
    }
    return stock;
}
HRESULT WINAPI SetTexture(IDirect3DDevice9* d, DWORD slot, IDirect3DBaseTexture9* stock) {
    auto tex = SelectTexture(d, stock);
    HRESULT hr = d->SetTexture(slot, tex);
    return FAILED(hr) && tex != stock ? d->SetTexture(slot, stock) : hr;
}

// BB93B0 dispatches one mesh section to the active pass. On return the
// original bindings are still live. Faith's generic black hair has *shared*
// dummy maps. Never substitute those globally or in any other permutation.
using SubmitFn = void(__cdecl*)(void*, void*);
SubmitFn submit;
template<class Shader> bool ReadHash(Shader* s, uint32_t& h) {
    uint8_t bytes[8192];
    UINT n=0;
    if (!s || FAILED(s->GetFunction(nullptr,&n)) || !n || n>sizeof bytes ||
        FAILED(s->GetFunction(bytes,&n))) return false;
    h=2166136261u;
    for (unsigned i=0;i<n;++i) h=(h^bytes[i])*16777619u;
    return true;
}
// Keep one nonmatching pixel program too. Never remember a failed read.
template<class Shader> bool Verified(Shader* s, Shader*& known, uint32_t expected, Shader** other=nullptr) {
    if (!s) return false;
    if (s==known) return true;
    if (other && s==*other) return false;
    uint32_t hash;
    if (!ReadHash(s,hash)) return false;
    const bool match=hash==expected;
    if (!match && !other) return false;
    Shader*& slot=match ? known : *other;
    s->AddRef();
    if (slot) slot->Release();
    slot=s;
    return match;
}
bool IsHair(unsigned first, unsigned count, unsigned start, unsigned last) {
    return last==12000 && ((first==52404 && count==1396 && start==10181) ||
                          (first==56592 && count==1133 && start==11252));
}
void __cdecl Submit(void* pdi, void* mesh) {
    submit(pdi,mesh);
    if (!hair || At<uintptr_t>(pdi,0)!=character::LightPass || !device) return;
    unsigned first=At<unsigned>(mesh,0xB0), count=At<unsigned>(mesh,0xB4);
    unsigned start=At<unsigned>(mesh,0xB8), last=At<unsigned>(mesh,0xBC);
    if (!IsHair(first,count,start,last)) return;
    auto d=device;
    IDirect3DPixelShader9* ps=nullptr;
    IDirect3DVertexShader9* vs=nullptr;
    IDirect3DBaseTexture9 *normal=nullptr, *colour=nullptr;
    character::States state{};
    DWORD linear=1, srgb=0;
    float material[4];
    if (SUCCEEDED(d->GetPixelShader(&ps)) && Verified(ps,hairPS,0x777695CC,&otherPS) &&
        SUCCEEDED(d->GetVertexShader(&vs)) && Verified(vs,hairVS,0xC0BCF0EE) &&
        SUCCEEDED(d->GetPixelShaderConstantF(0,material,1)) &&
        !material[0] && !material[1] && !material[2] &&
        SUCCEEDED(d->GetSamplerState(2,D3DSAMP_SRGBTEXTURE,&linear)) && !linear &&
        SUCCEEDED(d->GetSamplerState(3,D3DSAMP_SRGBTEXTURE,&srgb)) && srgb &&
        state.Read(d) && state.Eligible() &&
        SUCCEEDED(d->GetTexture(2,&normal)) && normal && SUCCEEDED(d->GetTexture(3,&colour)) && colour) {
        if (SUCCEEDED(d->SetRenderState(D3DRS_ZFUNC,D3DCMP_EQUAL)) &&
            SUCCEEDED(d->SetRenderState(D3DRS_COLORWRITEENABLE,7)) &&
            SUCCEEDED(d->SetTexture(2,textures[kCount])) &&
            SUCCEEDED(d->SetTexture(3,textures[kCount+1])) &&
            SUCCEEDED(d->SetPixelShader(hair)) &&
            SUCCEEDED(d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,start,last-start+1,first,count))) {
            static bool reported;
            if (!reported) { reported=true; Log("CharacterModels: hair lighting drawn"); }
        }
        d->SetPixelShader(ps);
        d->SetTexture(3,colour);
        d->SetTexture(2,normal);
        d->SetRenderState(D3DRS_COLORWRITEENABLE,state.mask);
        d->SetRenderState(D3DRS_ZFUNC,state.func);
    }
    if (normal) normal->Release();
    if (colour) colour->Release();
    if (vs) vs->Release();
    if (ps) ps->Release();
}


// At the checked instruction ECX still holds the device vtable. Tail jump
// to the original COM method with its untouched stack on every ordinary bind.
__declspec(naked) void Dispatch() {
    __asm {
        cmp byte ptr [active],0
        je stock
        mov eax,[esp+0Ch]
        shr eax,4
        and eax,0FFFh
        cmp word ptr candidates[eax*2],0
        jne check
    stock:
        jmp dword ptr [ecx+104h]
    check:
        jmp SetTexture
    }
}

bool Early() {
    if (!CfgBool("Modules","GraphicsEffects",true)) return false;
    uint8_t method[11] = {0x8B,0x08,0x52,0x56,0x50,0xB8,0,0,0,0,0x90};
    uintptr_t fn = uintptr_t(Dispatch);
    memcpy(method + 6, &fn, 4);
    installed = HookFn(0x018B7A30, (void*)Destroy, (void**)&destroy,
                    "\x6A\xFF\x68\xD8\x3B\xA3\x01", 7, "character texture destruction") &&
        PatchCall(0x00C04E4A, 0x004031A0, (void*)Created, "character texture init") &&
        PatchCall(0x00C05157, 0x004031A0, (void*)Created, "character texture streaming") &&
        HookFn(0x00BB93B0, (void*)Submit, (void**)&submit,
               "\x8B\x4C\x24\x04\x8B\x01", 6, "opaque hair section") &&
        PatchBytes(0x018BA5CE, method, "\x8B\x08\x52\x56\x50\x8B\x81\x04\x01\x00\x00", 11, "character sampler");
    if (installed) {
        EffectHooks hooks{};
        hooks.wantPostScene = WantChange;
        hooks.onPostScene = Apply;
        hooks.onReset = Reset;
        RegisterEffect(hooks);
    }
    return installed;
}
void Change(bool on) {
    enabled = on;
    wanted.store(on);
    if (on) Prepare();
    else delete pending.exchange(nullptr);
    Log("CharacterModels: %d", int(on));
}
void Ready() {
    Change(CfgInt("Graphics","CharacterModels",1) == 1);
    RegisterMenuSetting("Graphics","CharacterModels", [](const char* v) { Change(*v == '1'); });
}
void Tick(float) {
    if (reload.load(std::memory_order_relaxed) && reload.exchange(false) && enabled && !pending.load()) Prepare();
}
} // namespace
UB_MODULE(characterModels, "CharacterModels", Early, Ready, Tick, nullptr);
