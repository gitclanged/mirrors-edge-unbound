// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW d3dcompiler.lib user32.lib advapi32.lib
// The rule of city_shader.cpp on programs of our own, through the game's own SetBoundShaderState and a hidden device, and on every program of the
// installed game (read only, nothing is kept). Without a graphics card or without the game those parts are left out and say so.
// With arguments it draws the game's programs, original and ours, and compares every bit:
//   city_shader_test.exe draw <d3d9.dll or -> <first> <every n-th> [rest]      make <d3d9.dll or -> <programs> for time and memory
//        With DXVK set DXVK_CONFIG=dxvk.enableGraphicsPipelineLibrary=False: the pipelines it links quickly for the first drawings throw away fewer
//        pixels in programs with texkill than the ones that replace them (and than Microsoft's), in the game's programs as in ours.
//   city_shader_test.exe cost <d3d9.dll or -> <programs> for the time on the card, a whole screen of glass at 2560x1440
#include "game_image.h"
#include "../src/render/city_shader.cpp"
#include <d3dcompiler.h>
#include <psapi.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#pragma comment(lib, "psapi.lib")

namespace ub {
bool PatchBytes(uintptr_t at, const void* bytes, const void* expect, size_t n, const char*) { CHECK(!memcmp((void*)at, expect, n)); memcpy((void*)at, bytes, n); return true; }
bool HookSlot(uintptr_t table, unsigned offset, uintptr_t, void* detour, void** original, const char*) {
    DWORD old;
    void** p = (void**)(table + offset);
    CHECK(VirtualProtect(p, 4, PAGE_EXECUTE_READWRITE, &old));
    *original = *p;
    *p = detour;
    return true;
}
void SetSampler(IDirect3DDevice9* d, DWORD slot, IDirect3DBaseTexture9* tex, bool linear) {      // as in effects.cpp
    const DWORD f = linear ? D3DTEXF_LINEAR : D3DTEXF_POINT;
    d->SetTexture(slot, tex);
    d->SetSamplerState(slot, D3DSAMP_MINFILTER, f);
    d->SetSamplerState(slot, D3DSAMP_MAGFILTER, f);
    d->SetSamplerState(slot, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(slot, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(slot, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    d->SetSamplerState(slot, D3DSAMP_SRGBTEXTURE, FALSE);
}
}
namespace {
using namespace ub::city;
using Code = std::vector<DWORD>;
bool whole_game = false;                                                       // drawing all of its programs
#define OK(x) do { const HRESULT hr_ = (x); if (FAILED(hr_)) Failed(hr_, __LINE__, #x); } while (0)
void Failed(HRESULT hr, int line, const char* what) {
    const bool taken = hr == D3DERR_DEVICELOST && !whole_game;                    // a game in full screen beside this test can do that to any device
    printf(taken ? "another program took the screen (line %d, %s, %08lX): drawing was NOT tested to the end\n" : "FAIL line %d: %s = %08lX\n", line, what, hr);
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), taken ? 0 : 1);
}

Code Compile(const char* text, const char* profile, std::vector<std::string> names = {}) {
    std::vector<D3D_SHADER_MACRO> macros;
    for (auto& n : names) macros.push_back({ n.c_str(), "1" });
    macros.push_back({});
    ID3DBlob *bytes = nullptr, *errors = nullptr;
    if (FAILED(D3DCompile(text, strlen(text), nullptr, macros.data(), nullptr, "main", profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &bytes, &errors))) {
        printf("%s\n", errors ? (char*)errors->GetBufferPointer() : "no compiler");
        exit(1);
    }
    Code code((DWORD*)bytes->GetBufferPointer(), (DWORD*)((char*)bytes->GetBufferPointer() + bytes->GetBufferSize()));
    bytes->Release();
    if (errors) errors->Release();
    return code;
}

// A material as the game builds them: mask, tint, a glint from the cube's 10th power, light and fog.
const char* kFacade = R"(
#ifdef MOVING
samplerCUBE SHBasisCubeTextures[2] : register(s0);
#endif
#ifdef LIGHT
sampler2D LightAttenuationTexture : register(s0);
#ifdef BAKED
sampler2D ShadowTexture : register(s1);
#endif
#endif
#ifdef BASE
sampler2D LightMapTextures[3] : register(s0);
#endif
sampler2D Texture2D_0 : register(s3);
samplerCUBE TextureCube_0 : register(s4);
#ifdef TWO
samplerCUBE TextureCube_1 : register(s5);
#endif
#ifdef FULL
sampler2D More[10] : register(s6);
#endif
float4 tint : register(c0), nothing : register(c50);
struct In {
    float2 lm : TEXCOORD0; float2 uv : TEXCOORD1;
#ifdef VERTEX
    float3 a : TEXCOORD2;
#endif
#if defined(LIGHT) && defined(PERVERTEX)
    float4 five : TEXCOORD5;
#elif defined(LIGHT)
    float3 five : TEXCOORD5;
#endif
    float3 view : TEXCOORD6; float4 fog : TEXCOORD7;
};
float4 main(In i) : COLOR0 {
    float4 m = tex2D(Texture2D_0, i.uv);
    float3 r = reflect(-normalize(i.view), normalize(float3(m.xy * .2, 1)));
    float4 cube = texCUBE(TextureCube_0, r);
#ifdef TWO
    cube = lerp(cube, texCUBE(TextureCube_1, r.yzx), m.b);
#endif
    float3 c = lerp(m.rgb * tint.rgb, cube.rgb * tint.a, m.a * (.2 + .8 * pow(1 - saturate(r.z), 5))) + pow(cube.rgb, 10) * m.g + cube.a * .1;
    float3 l = .5;
#ifdef BASE
    l = tex2D(LightMapTextures[0], i.lm).rgb + tex2D(LightMapTextures[1], i.lm).rgb * .5 + tex2D(LightMapTextures[2], i.lm).rgb * .25;
#endif
#ifdef VERTEX
    l = i.a;
#endif
#ifdef LIGHT
    l = tex2D(LightAttenuationTexture, i.lm).rgb * saturate(dot(i.five.xyz, r));
#ifdef BAKED
    l *= tex2D(ShadowTexture, i.lm).r;
#endif
#ifdef PERVERTEX
    l *= i.five.w;
#endif
#endif
#ifdef MOVING
    l = texCUBE(SHBasisCubeTextures[0], r).rgb + texCUBE(SHBasisCubeTextures[1], r).rgb;
#endif
#ifdef FULL
    for (int k = 0; k < 10; ++k) l += tex2D(More[k], i.uv * k).rgb;
#endif
#ifdef BARE
    return cube + float4(l * nothing.rgb, 0);
#endif
    return float4(c * l * i.fog.a + i.fog.rgb, 1);
})";

UINT Instructions(const Code& code, unsigned op) {
    UINT n = 0;
    for (UINT i = 1; i < code.size() - 1; i += Length(code[i])) n += (code[i] & D3DSI_OPCODE_MASK) == op;
    return n;
}
bool Ours(const Code& code, Code& out, bool baked = true) {
    Facts f;
    if (!Look(code.data(), (UINT)code.size(), f) || !f.cubes || f.baked != baked || !f.plain || f.samplers >> kSampler & 1) return false;
    Rewrite(code.data(), (UINT)code.size(), f, out);
    return true;
}

void Rules() {
    Code out;
    auto takes = [&](std::vector<std::string> names) { return Ours(Compile(kFacade, "ps_3_0", names), out); };
    CHECK(takes({ "BASE" }) && takes({ "VERTEX" }) && takes({ "LIGHT", "BAKED" }) && takes({ "LIGHT", "PERVERTEX" }) && takes({ "BASE", "TWO" }));
    CHECK(!takes({}) && !takes({ "LIGHT" }) && !takes({ "MOVING" }) && !takes({ "BASE", "FULL" }));
    const Code one = Compile(kFacade, "ps_3_0", { "BASE" }), two = Compile(kFacade, "ps_3_0", { "BASE", "TWO" });
    CHECK(Ours(one, out) && Instructions(out, D3DSIO_ADD) == Instructions(one, D3DSIO_ADD) + 1 && Instructions(out, D3DSIO_COMMENT) == 0);
    CHECK(Ours(two, out) && Instructions(out, D3DSIO_ADD) == Instructions(two, D3DSIO_ADD) + 2 && Instructions(out, D3DSIO_TEX) == Instructions(two, D3DSIO_TEX) + 1);
    // What it does not know it leaves alone, also when the bytes are broken anywhere.
    Facts f;
    Code vertex = one;
    vertex[0] = D3DVS_VERSION(3, 0);
    CHECK(!Look(vertex.data(), (UINT)vertex.size(), f));
    for (UINT n = 0; n < one.size(); ++n) { f = {}; CHECK(!Look(one.data(), n, f)); }
    for (int i = 0; i < 200000; ++i) {
        Code bad = one;
        for (int k = game::Random() % 3; k >= 0; --k) bad[game::Random() % bad.size()] ^= 1u << game::Random() % 32;
        f = {};
        if (Look(bad.data(), (UINT)bad.size(), f) && f.cubes && f.baked && f.plain) Rewrite(bad.data(), (UINT)bad.size(), f, out);
    }
}

// The table against the simplest thing that does the same.
void Memory() {
    Table t;
    std::map<uintptr_t, unsigned> truth;
    for (unsigned i = 0; i < 200000; ++i) {
        const uintptr_t key = 0x1000 + (game::Random() % 3000) * 8;
        auto p = (IDirect3DPixelShader9*)key;
        Entry* e = t.Find(p);
        CHECK(!!e == !!truth.count(key) && (!e || (e->game == p && uintptr_t(e->ours) == truth[key])));
        if (e) { t.Erase(e); truth.erase(key); }
        else { t.Add({ p, (IDirect3DPixelShader9*)(uintptr_t)i, false }); truth[key] = i; }
    }
    size_t n = 0;
    t.Each([&](Entry& e) { ++n; CHECK(truth[uintptr_t(e.game)] == uintptr_t(e.ours)); });
    CHECK(n == truth.size());
}

// ---- the game's shader cache: the kind of every pixel program and its code
struct Program { Code code; bool baked, moving; };
std::vector<Program> Installed() {
    std::vector<Program> list;
    std::filesystem::path cache;
    if (auto path = _wgetenv(L"UNBOUND_SHADERS")) cache = path;
    else {
        const auto exe = test_files::InstalledGame();
        if (exe.empty()) return list;
        cache = exe.parent_path().parent_path() / L"TdGame/CookedPC/RefShaderCache-PC-D3D-SM3.upk";
    }
    FILE* f = _wfopen(cache.c_str(), L"rb");
    if (!f) return list;
    fseek(f, 0, SEEK_END);
    std::vector<char> d(ftell(f));
    rewind(f);
    fread(d.data(), 1, d.size(), f);
    fclose(f);
    auto u = [&](size_t o) { CHECK(o + 4 <= d.size()); unsigned v; memcpy(&v, &d[o], 4); return v; };
    size_t o = 16 + u(12);
    const unsigned names = u(o + 4);
    size_t at = u(o + 8);
    std::vector<std::string> name;
    for (unsigned i = 0; i < names; ++i) { name.push_back(&d[at + 4]); at += 12 + u(at); }
    at = u(8) + 13;
    for (int k = 0; k < 2; ++k) at += 4 + 12 * u(at);                         // checksums of program types and of vertex types
    std::map<std::string, size_t> seen;
    unsigned n = u(at);
    for (at += 4; n--; at = u(at + 24)) {
        if (d[at + 29] != 1) continue;                                          // a pixel program
        const std::string& type = name.at(u(at));
        const std::string bytes(&d[at + 34], u(at + 30));
        const bool light = type.find("TLight") == 0, base = type.find("TBasePass") == 0;
        const bool moving = (base && type.find("FNoLightMap") != type.npos) || (light && type.find("FNoStaticShadowing") != type.npos);
        auto [it, fresh] = seen.try_emplace(bytes, list.size());
        if (fresh) list.push_back({ Code((DWORD*)bytes.data(), (DWORD*)(bytes.data() + bytes.size())), false, false });
        if (light || base) (moving ? list[it->second].moving : list[it->second].baked) = true;
    }
    return list;
}
void AllPrograms() {
    const auto all = Installed();
    if (all.empty()) { puts("the game's shader cache is not here: its programs were not checked"); return; }
    // Programs that character_light.cpp and character_best.cpp know by their hash are never replaced. The one of glass_reflections.cpp is: Original().
    const unsigned known[] = { 0x4F75AC58, 0xF439BF92, 0x985316AA, 0x2B6A8D35, 0x8C838ABD, 0xF966A26E, 0x777695CC, 0xAF39A468, 0xCFA2FA54, 0xFAB03E4C };
    auto hash = [](const Code& c) { unsigned h = 2166136261u; for (size_t i = 0; i < c.size() * 4; ++i) h = (h ^ ((const uint8_t*)c.data())[i]) * 16777619u; return h; };
    unsigned painted = 0, noTexcoord = 0, boosted = 0, boostVertex = 0;
    unsigned bevel = 0, cube = 0, ours = 0, full = 0, odd = 0, wrong = 0, missed = 0, unreadable = 0;
    size_t before = 0, after = 0;
    Code out;
    const double start = ub::Now();
    for (auto& p : all) {
        Facts f;
        if (!Look(p.code.data(), (UINT)p.code.size(), f)) { ++unreadable; continue; }
        if (!f.cubes && PaintedProgram(p.code.data(), (UINT)p.code.size())) {
            CHECK(f.plain && !(f.samplers >> kSampler & 1) && p.baked && !p.moving);
            noTexcoord += !f.baked;
            Rewrite(p.code.data(), (UINT)p.code.size(), f, out);
            CHECK(Instructions(out, D3DSIO_MAD) == Instructions(p.code, D3DSIO_MAD) + 2);
            CHECK(Instructions(out, D3DSIO_TEX) == Instructions(p.code, D3DSIO_TEX) + 1);
            CHECK(out[out.size()-8] == 0x80270800 && !memcmp(&out[out.size()-4], &p.code[p.code.size()-4], 16));
            Code checked = out;
            checked.insert(checked.begin()+1, p.code.begin()+1, p.code.begin()+1+Length(p.code[1]));
            Facts edited;
            CHECK(Look(checked.data(), (UINT)checked.size(), edited) && edited.samplers == (f.samplers | 1u << kSampler));
            CHECK(!edited.cubes && edited.temps == f.temps + 2 && edited.temps <= 32);
            Code changed = p.code;
            changed[changed.size()-7] ^= 1;
            CHECK(!PaintedProgram(changed.data(), (UINT)changed.size()));
            ++painted;
        }
        if (!f.cubes) continue;
        ++cube;
        if (PaintedProgram(p.code.data(), (UINT)p.code.size(), true)) {
            CHECK(f.plain && !(f.samplers >> kSampler & 1) && p.baked && !p.moving);
            boostVertex += !f.baked;
            Rewrite(p.code.data(), (UINT)p.code.size(), f, out);
            CHECK(Instructions(out, D3DSIO_MAD) >= Instructions(p.code, D3DSIO_MAD) + 3);
            CHECK(Instructions(out, D3DSIO_TEX) == Instructions(p.code, D3DSIO_TEX) + 1);
            CHECK(out[out.size()-8] == 0x80270800 && !memcmp(&out[out.size()-4], &p.code[p.code.size()-4], 16));
            Code changed = p.code;
            changed[changed.size()-7] ^= 1;
            CHECK(!PaintedProgram(changed.data(), (UINT)changed.size(), true));
            CHECK(!PaintedProgram(p.code.data(), (UINT)p.code.size()));
            ++boosted;
        }
        missed += !f.baked && p.baked && !p.moving;
        if (!f.baked) continue;
        wrong += p.moving && !p.baked;
        if (f.samplers >> kSampler & 1) { ++full; continue; }
        if (!f.plain) { ++odd; continue; }
        Rewrite(p.code.data(), (UINT)p.code.size(), f, out);
        const unsigned h = hash(p.code);
        for (unsigned k : known) CHECK(h != k);
        bevel += h == 0xBAA95438;
        ++ours;
        before += p.code.size() * 4;
        after += out.size() * 4;
        Facts g;                                                                // and the result is in order: same reads, one more sampler, body where it was
        out.insert(out.begin() + 1, p.code.begin() + 1, p.code.begin() + 1 + Length(p.code[1]));
        CHECK(Look(out.data(), (UINT)out.size(), g) && g.samplers == (f.samplers | 1u << kSampler) && g.cubes == f.cubes && g.temps == f.temps + 2 && g.temps <= 32);
    }
    printf("%zu programs of the game in %.0f ms: %u read a cube of a material, %u of them get the picture (%.0f -> %.0f bytes), %u have no sampler left, %u do not fit the rule, "
           "%u unreadable. Baked light: %u wrongly seen, %u not seen\n", all.size(), (ub::Now() - start) * 1000, cube, ours, double(before) / ours, double(after) / ours,
           full, odd, unreadable, wrong, missed);
    printf("%u painted base passes verified, %u outside the cube rule\n", painted, noTexcoord);
    printf("%u stronger cube base passes verified, %u outside the cube rule\n", boosted, boostVertex);
    CHECK(painted == 60 && boosted == 691);
    CHECK(bevel == 1 && ours > 10000 && (full + odd) * 100 < ours && wrong * 100 < cube && missed * 50 < cube && !unreadable);
}

// ---- drawing
const char* kQuad = R"(
float4 base[10] : register(c0); float4 dx[10] : register(c10); float4 dy[10] : register(c20);
struct Out { float4 pos : POSITION; float4 c0 : COLOR0; float4 c1 : COLOR1; float4 t[8] : TEXCOORD0; };
Out main(float4 p : POSITION) { Out o; o.pos = p; o.c0 = base[8] + p.x * dx[8] + p.y * dy[8]; o.c1 = base[9] + p.x * dx[9] + p.y * dy[9];
    for (int i = 0; i < 8; ++i) o.t[i] = base[i] + p.x * dx[i] + p.y * dy[i]; return o; })";
constexpr UINT side = 32;
struct Pixels {
    std::vector<float> v = std::vector<float>(side * side * 4);
    bool operator==(const Pixels& o) const { return !memcmp(v.data(), o.v.data(), v.size() * 4); }
    const float* At(UINT x, UINT y) const { return &v[(y * side + x) * 4]; }
};
struct Bench {
    HWND window = nullptr;
    IDirect3D9* d3d = nullptr;
    IDirect3DDevice9* d = nullptr;
    D3DPRESENT_PARAMETERS pp{};
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    IDirect3DTexture9* noise[8]{};
    IDirect3DSurface9 *target[5]{}, *copy = nullptr;

    bool Open(const char* dll) {
        HMODULE m = LoadLibraryExA(dll, nullptr, dll[1] == ':' ? LOAD_WITH_ALTERED_SEARCH_PATH : 0);
        auto create = m ? (IDirect3D9*(WINAPI*)(UINT))GetProcAddress(m, "Direct3DCreate9") : nullptr;
        d3d = create ? create(D3D_SDK_VERSION) : nullptr;
        if (!d3d) return false;
        window = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
        pp = { 64, 64, D3DFMT_X8R8G8B8, 1, D3DMULTISAMPLE_NONE, 0, D3DSWAPEFFECT_DISCARD, window, TRUE };
        pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
        return SUCCEEDED(d3d->CreateDevice(0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &d)) && (Make(), true);
    }
    IDirect3DTexture9* Texture(UINT w, UINT h, D3DFORMAT format, const void* data, UINT row) {
        IDirect3DTexture9* t = nullptr;
        D3DLOCKED_RECT r;
        OK(d->CreateTexture(w, h, 1, 0, format, D3DPOOL_MANAGED, &t, nullptr));
        OK(t->LockRect(0, &r, nullptr, 0));
        for (UINT y = 0; y < h; ++y) memcpy((char*)r.pBits + y * r.Pitch, (const char*)data + y * row, w * (format == D3DFMT_A32B32G32R32F ? 16 : 4));
        t->UnlockRect(0);
        return t;
    }
    IDirect3DTexture9* Picture(float r, float g, float b, float a, UINT w = side, UINT h = side) {
        std::vector<float> v;
        for (UINT i = 0; i < w * h; ++i) v.insert(v.end(), { r, g, b, a });
        return Texture(w, h, D3DFMT_A32B32G32R32F, v.data(), w * 16);
    }
    IDirect3DCubeTexture9* Cube(const float* rgba) {                         // one colour, or null: noise in 8 bits
        IDirect3DCubeTexture9* t = nullptr;
        const UINT n = rgba ? 1 : 16;
        OK(d->CreateCubeTexture(n, rgba ? 1 : 0, 0, rgba ? D3DFMT_A32B32G32R32F : D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr));
        for (UINT face = 0; face < 6; ++face) for (UINT l = 0, s = n; s; ++l, s /= 2) {
            D3DLOCKED_RECT r;
            OK(t->LockRect(D3DCUBEMAP_FACES(face), l, &r, nullptr, 0));
            for (UINT y = 0; y < s; ++y) for (UINT x = 0; x < s; ++x) {
                if (rgba) memcpy(r.pBits, rgba, 16);
                else ((DWORD*)((char*)r.pBits + y * r.Pitch))[x] = game::Random();
            }
            t->UnlockRect(D3DCUBEMAP_FACES(face), l);
        }
        return t;
    }
    void Targets() {
        for (auto& t : target) OK(d->CreateRenderTarget(side, side, D3DFMT_A32B32G32R32F, D3DMULTISAMPLE_NONE, 0, FALSE, &t, nullptr));
        OK(d->CreateOffscreenPlainSurface(side, side, D3DFMT_A32B32G32R32F, D3DPOOL_SYSTEMMEM, &copy, nullptr));
    }
    void Make() {
        OK(d->CreateVertexShader(Compile(kQuad, "vs_3_0").data(), &vs));
        const D3DVERTEXELEMENT9 e[] = { { 0, 0, D3DDECLTYPE_FLOAT4, 0, D3DDECLUSAGE_POSITION, 0 }, D3DDECL_END() };
        OK(d->CreateVertexDeclaration(e, &decl));
        for (auto& t : noise) {
            std::vector<DWORD> v(32 * 32);
            for (auto& p : v) p = game::Random();
            t = Texture(32, 32, D3DFMT_A8R8G8B8, v.data(), 32 * 4);
        }
        Targets();
    }
    void States() {
        d->SetRenderState(D3DRS_ZENABLE, FALSE);
        d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        for (DWORD i = 0; i < 16; ++i) {
            d->SetTexture(i, noise[i % 8]);
            for (auto k : { D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER }) d->SetSamplerState(i, k, D3DTEXF_LINEAR);
            for (auto k : { D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV }) d->SetSamplerState(i, k, D3DTADDRESS_WRAP);
        }
        d->SetVertexShader(vs);
        d->SetVertexDeclaration(decl);
    }
    // The inputs of a material: the same for the same seed.
    void Inputs(unsigned seed) {
        float v[30][4], c[kPlace][4];
        unsigned x = seed * 2654435761u + 12345;
        auto next = [&] { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return (x >> 8) / 16777216.0f; };
        for (int i = 0; i < 30; ++i) for (auto& f : v[i]) f = i < 10 ? .2f + next() : next() * .8f - .4f;
        for (auto& r : c) for (auto& f : r) f = .1f + next() * .8f;
        memset(c[50], 0, sizeof c[50]);                                         // `nothing` above
        d->SetVertexShaderConstantF(0, v[0], 30);
        d->SetPixelShaderConstantF(0, c[0], kPlace);
    }
    void Quad(IDirect3DSurface9* to, const D3DVIEWPORT9* view = nullptr) {
        static const float q[4][4] = { { -1, 1, 0, 1 }, { 1, 1, 0, 1 }, { -1, -1, 0, 1 }, { 1, -1, 0, 1 } };
        OK(d->SetRenderTarget(0, to));
        if (view) d->SetViewport(view);
        d->BeginScene();
        OK(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, 16));
        d->EndScene();
    }
    Pixels Read(IDirect3DSurface9* from) {
        Pixels p;
        D3DLOCKED_RECT r;
        OK(d->GetRenderTargetData(from, copy));
        OK(copy->LockRect(&r, nullptr, D3DLOCK_READONLY));
        for (UINT y = 0; y < side; ++y) memcpy(&p.v[y * side * 4], (char*)r.pBits + y * r.Pitch, side * 16);
        copy->UnlockRect();
        return p;
    }
    void Reset() {
        IDirect3DSurface9* back = nullptr;
        OK(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back));
        d->SetRenderTarget(0, back);
        back->Release();
        for (auto& t : target) { t->Release(); t = nullptr; }
        copy->Release();
        OK(d->Reset(&pp));
        Targets();
        States();
    }
};

// The game's SetBoundShaderState (0x18BB3F0) with the least of its surroundings.
struct Bound { void* unused[2]; IDirect3DVertexDeclaration9* decl; IDirect3DVertexShader9* vs; IDirect3DPixelShader9* ps; };
void Bind(Bench& b, IDirect3DPixelShader9* ps) {
    void* rhi[5] = { nullptr, nullptr, nullptr, nullptr, b.d };
    Bound s = { {}, b.decl, b.vs, ps };
    ((void(__thiscall*)(void*, void*))0x18BB3F0)(rhi, &s.decl);
}
constexpr RECT whole{ 0, 0, side, side };

float Far(const Pixels& a, const Pixels& b) {
    float most = 0;
    for (size_t i = 0; i < a.v.size(); ++i) most = std::max(most, std::fabs(a.v[i] - b.v[i]) / std::max(1.f, std::fabs(b.v[i])));
    return most;
}

void Drawing(const char* dll) {
    static Bench b;
    if (!b.Open(dll)) { puts("no graphics card for a hidden device: nothing was drawn"); return; }
    IDirect3DDevice9* d = b.d;
    // The offline test checks tokens. On a machine with D3D also ask the
    // device to accept every painted variant before the binding tests.
    for (auto& p : Installed()) {
        const UINT n = UINT(p.code.size());
        if (!PaintedProgram(p.code.data(), n) && !PaintedProgram(p.code.data(), n, true)) continue;
        Facts f;
        CHECK(Look(p.code.data(), n, f));
        Code modified;
        Rewrite(p.code.data(), n, f, modified);
        IDirect3DPixelShader9* made = nullptr;
        OK(d->CreatePixelShader(modified.data(), &made));
        made->Release();
    }
    b.States();
    IDirect3DCubeTexture9* cube = b.Cube(nullptr);
    auto program = [&](std::vector<std::string> names) { IDirect3DPixelShader9* p = nullptr; OK(d->CreatePixelShader(Compile(kFacade, "ps_3_0", names).data(), &p)); return p; };
    auto draw = [&](IDirect3DPixelShader9* ps, int to = 0, const D3DVIEWPORT9* view = nullptr) { Bind(b, ps); b.Quad(b.target[to], view); return b.Read(b.target[to]); };
    auto cubes = [&](IDirect3DBaseTexture9* t) { d->SetTexture(4, t); d->SetTexture(5, t); };
    IDirect3DPixelShader9 *base = program({ "BASE" }), *two = program({ "BASE", "TWO" }), *bare = program({ "BASE", "BARE" }), *vertex = program({ "VERTEX", "BARE" }),
                          *none = program({ "BARE" }), *full = program({ "BASE", "FULL" }), *now = nullptr;
    b.Inputs(1);
    cubes(cube);

    // Without Begin nothing is there: no patch, no second program.
    const uint8_t* site = (uint8_t*)0x18BB433;
    const Pixels stock = draw(base), stockTwo = draw(two), stockFull = draw(full), stockBare = draw(bare), stockNone = draw(none);
    CHECK(site[0] == 0x8B && !Seen().looked && !release);
    CHECK(!Begin(d, nullptr, whole) && !active && site[0] == 0x8B);

    // Alpha 0 with a wild picture: every bit as before.
    std::vector<float> wild;
    for (UINT i = 0; i < side * side; ++i) wild.insert(wild.end(), { game::Uniform(-9, 9), game::Uniform(0, 99), game::Uniform(0, 1), 0 });
    IDirect3DTexture9* clear = b.Texture(side, side, D3DFMT_A32B32G32R32F, wild.data(), side * 16);
    CHECK(Begin(d, clear, whole) && site[0] == 0xBA);
    CHECK(draw(base) == stock && draw(two) == stockTwo && draw(none) == stockNone && draw(bare) == stockBare);
    OK(d->GetPixelShader(&now));
    CHECK(now != bare && Original(now) == bare && Original(none) == none && Seen().glass == 3 && Seen().looked == 4);
    now->Release();
    End();
    OK(d->GetPixelShader(&now));
    CHECK(now == bare);                                                         // the game's own is bound again
    now->Release();
    CHECK(draw(base) == stock);

    // Alpha 1: as if the cube itself had the colour of the picture, through mask, tint, glint, light and fog. Alpha 0.25: a quarter of the way.
    const float old[4] = { .1f, .9f, .4f, .7f }, colour[4] = { .8f, .3f, .55f, .7f }, quarter[4] = { .275f, .75f, .4375f, .7f };
    IDirect3DCubeTexture9 *cOld = b.Cube(old), *cNew = b.Cube(colour), *cQuarter = b.Cube(quarter);
    for (auto ps : { base, two }) {
        cubes(cNew);
        const Pixels want = draw(ps);
        cubes(cQuarter);
        const Pixels part = draw(ps);
        cubes(cOld);
        const Pixels before = draw(ps);
        for (float a : { 1.f, .25f }) {
            IDirect3DTexture9* p = b.Picture(colour[0], colour[1], colour[2], a);
            CHECK(Begin(d, p, whole));
            const Pixels got = draw(ps);
            CHECK(Far(got, a == 1 ? want : part) < 1e-5f && Far(got, before) > .05f);
            End();
            p->Release();
        }
    }
    // The picture stays in the range of the cube, whatever is in it.
    IDirect3DTexture9* hot = b.Picture(40, -3, .5f, 7);
    CHECK(Begin(d, hot, whole));
    Pixels p = draw(bare);
    CHECK(std::fabs(p.At(5, 9)[0] - 1) < 1e-6f && std::fabs(p.At(5, 9)[1]) < 1e-6f && std::fabs(p.At(5, 9)[2] - .5f) < 1e-6f && std::fabs(p.At(5, 9)[3] - .7f) < 1e-6f);
    // Things that move keep their cube.
    CHECK(draw(none).At(5, 9)[0] == old[0]);
    End();

    // The right place: every pixel gets its own texel, also when the scene fills only a part of the target, and in between for a picture of half the size.
    std::vector<float> ramp;
    for (UINT y = 0; y < 16; ++y) for (UINT x = 0; x < 20; ++x) ramp.insert(ramp.end(), { x / 32.f, y / 32.f, 0, 1 });
    IDirect3DTexture9 *map = b.Texture(20, 16, D3DFMT_A32B32G32R32F, ramp.data(), 20 * 16), *half = b.Texture(10, 8, D3DFMT_A32B32G32R32F, ramp.data(), 20 * 16);
    const D3DVIEWPORT9 part{ 7, 3, 20, 16, 0, 1 };
    const RECT view{ 7, 3, 27, 19 };
    CHECK(Begin(d, map, view));
    p = draw(bare, 0, &part);
    for (UINT y = 0; y < 16; ++y) for (UINT x = 0; x < 20; ++x) CHECK(p.At(x + 7, y + 3)[0] == x / 32.f && p.At(x + 7, y + 3)[1] == y / 32.f);
    CHECK(Begin(d, half, view));                                                // a second Begin without End is allowed
    p = draw(vertex, 0, &part);
    for (UINT y = 1; y < 15; ++y) for (UINT x = 1; x < 19; ++x)
        CHECK(std::fabs(p.At(x + 7, y + 3)[0] - (x - .5f) / 64) < 2e-4f && std::fabs(p.At(x + 7, y + 3)[1] - (y - .5f) / 64) < 2e-4f);
    End();

    // A program that needs all 16 samplers keeps its cube and takes ours away for a moment.
    CHECK(Begin(d, map, whole));
    cubes(cube);
    b.Inputs(1);
    Bind(b, full);
    CHECK(lost && Seen().full == 1);
    b.States();                                                                 // the game sets every sampler of a program after binding it
    cubes(cube);
    b.Quad(b.target[0]);
    CHECK(b.Read(b.target[0]) == stockFull);
    cubes(cOld);
    p = draw(bare);
    CHECK(!lost && p.At(31, 0)[0] == 19 / 32.f);
    End();

    // Smoothed edges: a pixel at an edge gets one place of the picture for all its samples.
    IDirect3DSurface9 *fine = nullptr, *flat = nullptr, *seen = nullptr;
    if (SUCCEEDED(d->CreateRenderTarget(side, side, D3DFMT_A16B16G16R16F, D3DMULTISAMPLE_4_SAMPLES, 0, FALSE, &fine, nullptr))) {
        OK(d->CreateRenderTarget(side, side, D3DFMT_A16B16G16R16F, D3DMULTISAMPLE_NONE, 0, FALSE, &flat, nullptr));
        OK(d->CreateOffscreenPlainSurface(side, side, D3DFMT_A16B16G16R16F, D3DPOOL_SYSTEMMEM, &seen, nullptr));
        auto slant = [&](IDirect3DPixelShader9* ps) {
            static const float t[3][4] = { { -.9f, .97f, 0, 1 }, { .83f, .41f, 0, 1 }, { -.37f, -.93f, 0, 1 } };
            Bind(b, ps);
            OK(d->SetRenderTarget(0, fine));
            d->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1, 0);
            d->BeginScene();
            OK(d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, t, 16));
            d->EndScene();
            OK(d->StretchRect(fine, nullptr, flat, nullptr, D3DTEXF_NONE));
            OK(d->GetRenderTargetData(flat, seen));
            std::vector<uint16_t> v(side * side * 4);
            D3DLOCKED_RECT r;
            OK(seen->LockRect(&r, nullptr, D3DLOCK_READONLY));
            for (UINT y = 0; y < side; ++y) memcpy(&v[y * side * 4], (char*)r.pBits + y * r.Pitch, side * 8);
            seen->UnlockRect();
            return v;
        };
        cubes(cube);
        const auto want = slant(base);
        cubes(cNew);
        const auto wantNew = slant(base);
        cubes(cube);
        CHECK(Begin(d, clear, whole) && slant(base) == want);
        IDirect3DTexture9* one = b.Picture(colour[0], colour[1], colour[2], 1);
        cubes(cOld);
        CHECK(Begin(d, one, whole));
        const auto got = slant(base);
        int most = 0, edges = 0;                                                // half floats: neighbours differ by 1, 0x3C00 is 1.0
        for (size_t i = 0; i < got.size(); ++i) most = std::max(most, std::abs(got[i] - wantNew[i])), edges += i % 4 == 3 && got[i] && got[i] != 0x3C00;
        CHECK(most <= 2);
        if (edges < 20) puts("this renderer drew the 4 samples alike: edges were not tested");
        End();
        one->Release();
        fine->Release();
        flat->Release();
        seen->Release();
    } else puts("no smoothing with 4 samples here");

    // An address that comes back belongs to a new program, and a reset leaves everything usable.
    cubes(cOld);
    CHECK(Begin(d, hot, whole));
    unsigned again = 0;
    const Code moves = Compile(kFacade, "ps_3_0", { "BARE" }), stays = Compile(kFacade, "ps_3_0", { "BASE", "BARE" });
    for (int i = 0; i < 201; ++i) {
        IDirect3DPixelShader9* q = nullptr;
        OK(d->CreatePixelShader(i & 1 ? moves.data() : stays.data(), &q));
        again += programs.Find(q) != nullptr;
        Bind(b, q);
        b.Quad(b.target[0]);
        if (i % 40 < 2) CHECK(b.Read(b.target[0]).At(3, 3)[0] == (i & 1 ? old[0] : 1.f));
        d->SetPixelShader(nullptr);
        q->Release();
    }
    CHECK(!again && !replaced);
    End();
    for (int i = 0; i < 3; ++i) {
        Drop();
        CHECK(!Seen().glass && !device);
        b.Reset();
        b.Inputs(1);
        cubes(cube);
        CHECK(draw(base) == stock && Begin(d, clear, whole) && draw(base) == stock);
        End();
    }
    // What the detour costs per program that the game binds.
    Bind(b, base);
    const int n = 200000;
    auto time = [&] { const double t = ub::Now(); for (int i = 0; i < n; ++i) Bind(b, i & 1 ? base : two); return (ub::Now() - t) * 1e9 / n; };
    double best[3] = { 1e9, 1e9, 1e9 };
    uint8_t ours[6];
    memcpy(ours, site, 6);
    for (int k = 0; k < 5; ++k) {
        memcpy((void*)site, "\x8B\x91\xAC\x01\x00\x00", 6);
        best[0] = std::min(best[0], time());
        memcpy((void*)site, ours, 6);
        best[1] = std::min(best[1], time());
        Begin(d, clear, whole);
        best[2] = std::min(best[2], time());
        End();
    }
    printf("binding a program: %.1f ns in the original, %.1f with the detour and no picture, %.1f with our program\n", best[0], best[1], best[2]);
    Drop();
    CHECK(!b.d->TestCooperativeLevel());
}

// ---- all programs of the game on a graphics card
int Draw(const char* dll, unsigned first, unsigned step, bool baked) {
    static Bench b;
    CHECK(b.Open(dll));
    IDirect3DDevice9* d = b.d;
    b.States();
    IDirect3DCubeTexture9* cube = b.Cube(nullptr);
    const float old[4] = { .1f, .9f, .4f, .7f }, colour[4] = { .8f, .3f, .55f, .7f };
    IDirect3DCubeTexture9 *cOld = b.Cube(old), *cNew = b.Cube(colour);
    std::vector<float> wild;
    for (UINT i = 0; i < side * side; ++i) wild.insert(wild.end(), { game::Uniform(0, 1), game::Uniform(0, 1), game::Uniform(0, 1), 0 });
    IDirect3DTexture9 *clear = b.Texture(side, side, D3DFMT_A32B32G32R32F, wild.data(), side * 16), *one = b.Picture(colour[0], colour[1], colour[2], 1);
    const auto all = Installed();
    unsigned n = 0, differ = 0, off = 0, shows = 0, finite = 0, notMade = 0;
    float most = 0;
    Code out;
    const double start = ub::Now(), limit = getenv("CITY_SECONDS") ? atof(getenv("CITY_SECONDS")) : 50;
    unsigned at = first;
    for (; at < all.size() && ub::Now() - start < limit; at += step) {
        const auto& code = all[at].code;
        if (!Ours(code, out, baked)) continue;
        Facts f;
        Look(code.data(), (UINT)code.size(), f);
        unsigned people = 0;                                                    // the cubes of the characters' light
        Samplers(code.data(), (UINT)code.size(), [&](const char* name, UINT slot, UINT count) { if (!strcmp(name, "SHBasisCubeTextures")) people |= ((1u << count) - 1) << slot; });
        IDirect3DPixelShader9 *game = nullptr, *ours = nullptr;
        OK(d->CreatePixelShader(code.data(), &game));
        if (FAILED(d->CreatePixelShader(out.data(), &ours))) { ++notMade; game->Release(); continue; }
        auto draw = [&](IDirect3DPixelShader9* ps, IDirect3DBaseTexture9* c, IDirect3DTexture9* picture, int to) {
            for (DWORD i = 0; i < 16; ++i) d->SetTexture(i, f.cubes >> i & 1 ? c : people >> i & 1 ? (IDirect3DBaseTexture9*)cube : b.noise[i % 8]);
            if (picture) {
                ub::SetSampler(d, kSampler, picture, false);
                const float place[] = { 1.f / side, 1.f / side, .5f / side, .5f / side };
                d->SetPixelShaderConstantF(kPlace, place, 1);
            }
            d->SetPixelShader(ps);
            OK(d->ColorFill(b.target[to], nullptr, 0));                         // so that a pixel thrown away on one side only is seen
            b.Quad(b.target[to]);
        };
        b.Inputs(at);
        draw(game, cube, nullptr, 0);
        draw(ours, cube, clear, 1);
        draw(game, cNew, nullptr, 2);
        draw(ours, cOld, one, 3);
        draw(game, cOld, nullptr, 4);
        const Pixels a = b.Read(b.target[0]), z = b.Read(b.target[1]), want = b.Read(b.target[2]), got = b.Read(b.target[3]), before = b.Read(b.target[4]);
        ++n;
        bool ok = true;
        for (float v : a.v) ok &= std::isfinite(v);
        finite += ok;
        if (!(a == z)) { if (++differ <= 5) printf("alpha 0 differs: program %u, by %g\n", at, Far(a, z)); }
        float x = 0;
        for (size_t i = 0; i < want.v.size(); ++i) if (std::isfinite(want.v[i])) x = std::max(x, std::isfinite(got.v[i]) ? std::fabs(got.v[i] - want.v[i]) / std::max(.01f, std::fabs(want.v[i])) : 1e9f);
        most = std::max(most, x);
        if (x > 1e-3f && ++off <= 5) printf("alpha 1 is off: program %u, by %g\n", at, x);
        shows += Far(want, before) > 1e-3f;
        game->Release();
        ours->Release();
    }
    printf("%s, %sprograms %u, %u, ... %u of %zu: %u drawn in %.0f s, %u not made, %u with a different bit at alpha 0, %u off at alpha 1 (most %g), %u finite everywhere, %u where the colour of the cube matters\n",
           dll, baked ? "" : "without baked light, ", first, first + step, at, all.size(), n, ub::Now() - start, notMade, differ, off, most, finite, shows);
    return differ || off || notMade || at < all.size();
}

// Time and memory of making them.
int Make(const char* dll, unsigned count) {
    static Bench b;
    CHECK(b.Open(dll));
    const auto all = Installed();
    std::vector<Code> stock, ours;
    Code out;
    for (unsigned i = 0; stock.size() < count * 5 && i < all.size(); ++i) {    // the first fifth only warms up
        const auto& c = all[(uint64_t)i * 7919 % all.size()].code;
        if (Ours(c, out)) { stock.push_back(c); ours.push_back(out); }
    }
    auto memory = [] {
        PROCESS_MEMORY_COUNTERS_EX m{};
        GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&m, sizeof m);
        MEMORYSTATUSEX s{ sizeof s };
        GlobalMemoryStatusEx(&s);
        return std::pair<double, double>(m.PrivateUsage / 1048576., s.ullAvailVirtual / 1048576.);
    };
    Sleep(500);
    CHECK(stock.size() == count * 5);
    for (int pass = 0; pass < 6; ++pass) {
        const auto before = memory();
        const bool mine = pass & 1;
        std::vector<double> t;
        std::vector<IDirect3DPixelShader9*> made;
        double rewrite = ub::Now();
        const auto &list = mine ? ours : stock;
        const unsigned first = pass < 2 ? 0 : count * (pass - 1);
        for (unsigned i = first; mine && i < first + count; ++i) Ours(stock[i], out);
        rewrite = ub::Now() - rewrite;
        for (unsigned i = first; i < first + count; ++i) {
            IDirect3DPixelShader9* p = nullptr;
            const double s = ub::Now();
            OK(b.d->CreatePixelShader(list[i].data(), &p));
            t.push_back(ub::Now() - s);
            made.push_back(p);
        }
        double sum = 0;
        for (double x : t) sum += x;
        std::sort(t.begin(), t.end());
        Sleep(4000);
        const auto after = memory();
        for (auto p : made) p->Release();
        Sleep(500);
        const auto end = memory();
        printf("%s, %s, %zu programs: made in %.1f us each (median %.1f, 99 %% %.1f, most %.1f), rule %.2f us each. Memory %+.2f KB each, addresses %+.2f KB each; after release %+.2f and %+.2f\n",
               dll, pass < 2 ? "warming up" : mine ? "ours" : "the game's", t.size(), sum / t.size() * 1e6, t[t.size() / 2] * 1e6, t[t.size() * 99 / 100] * 1e6, t.back() * 1e6, rewrite / t.size() * 1e6,
               (after.first - before.first) * 1024 / t.size(), (after.second - before.second) * 1024 / t.size(), (end.first - before.first) * 1024 / t.size(), (end.second - before.second) * 1024 / t.size());
    }
    return 0;
}

int Cost(const char* dll, unsigned count) {
    static Bench b;
    CHECK(b.Open(dll));
    IDirect3DDevice9* d = b.d;
    b.States();
    constexpr UINT w = 2560, h = 1440;
    IDirect3DSurface9* screen = nullptr;
    OK(d->CreateRenderTarget(w, h, D3DFMT_A16B16G16R16F, D3DMULTISAMPLE_NONE, 0, FALSE, &screen, nullptr));
    std::vector<DWORD> v(w * h);
    for (auto& p : v) p = game::Random() & 0xFFFFFF | 0x80000000;
    IDirect3DTexture9* picture = b.Texture(w, h, D3DFMT_A8R8G8B8, v.data(), w * 4);
    IDirect3DCubeTexture9* cube = b.Cube(nullptr);
    IDirect3DQuery9 *stamp[2], *disjoint, *freq;
    for (auto& q : stamp) OK(d->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q));
    OK(d->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &disjoint));
    OK(d->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &freq));
    auto value = [](IDirect3DQuery9* q, auto x) { HRESULT r; while ((r = q->GetData(&x, sizeof x, D3DGETDATA_FLUSH)) == S_FALSE) {} OK(r); return x; };
    const auto all = Installed();
    std::vector<double> before, more;
    Code out;
    for (unsigned i = 0; more.size() < count && i < all.size(); ++i) {
        const auto& code = all[(uint64_t)i * 7919 % all.size()].code;
        Facts f;
        if (!Ours(code, out) || !Look(code.data(), (UINT)code.size(), f)) continue;
        bool maps = false;
        Samplers(code.data(), (UINT)code.size(), [&](const char* name, UINT, UINT) { maps |= !strcmp(name, "LightMapTextures"); });
        if (!maps) continue;                                                    // the kind of most facades
        IDirect3DPixelShader9* ps[2];
        OK(d->CreatePixelShader(code.data(), &ps[0]));
        OK(d->CreatePixelShader(out.data(), &ps[1]));
        b.Inputs(i);
        for (DWORD k = 0; k < 16; ++k) d->SetTexture(k, f.cubes >> k & 1 ? (IDirect3DBaseTexture9*)cube : b.noise[k % 8]);
        ub::SetSampler(d, kSampler, picture, false);
        const float place[] = { 1.f / w, 1.f / h, .5f / w, .5f / h };
        d->SetPixelShaderConstantF(kPlace, place, 1);
        double best[2] = { 1e9, 1e9 };
        for (int round = 0; round < 12; ++round) for (int k = 0; k < 2; ++k) {
            disjoint->Issue(D3DISSUE_BEGIN);
            freq->Issue(D3DISSUE_END);
            d->SetPixelShader(ps[k]);
            b.Quad(screen);                                                     // warm
            stamp[0]->Issue(D3DISSUE_END);
            for (int n = 0; n < 4; ++n) b.Quad(screen);
            stamp[1]->Issue(D3DISSUE_END);
            disjoint->Issue(D3DISSUE_END);
            const UINT64 t1 = value(stamp[1], UINT64()), t0 = value(stamp[0], UINT64()), hz = value(freq, UINT64());
            if (!value(disjoint, BOOL()) && round) best[k] = std::min(best[k], double(t1 - t0) / hz * 1000 / 4);
        }
        before.push_back(best[0]);
        more.push_back(best[1] - best[0]);
        for (auto p : ps) p->Release();
    }
    std::sort(before.begin(), before.end());
    std::sort(more.begin(), more.end());
    const size_t n = more.size();
    printf("%s, %zu programs over the whole screen at %ux%u: %.3f ms in the original (median), ours %+.4f (median), %+.4f to %+.4f (10 to 90 %%)\n", dll, n, w, h, before[n / 2], more[n / 2], more[n / 10], more[n * 9 / 10]);
    return 0;
}
} // namespace

int main(int n, char** a) {
    // Offline cache and token checks without opening a window or a device.
    if (getenv("UNBOUND_SHADER_OFFLINE")) {
        Rules();
        Memory();
        AllPrograms();
        return 0;
    }
    game::Load(false);
    const char* dll = n > 2 && strcmp(a[2], "-") ? a[2] : "d3d9.dll";
    whole_game = n > 3;
    if (n > 4 && !strcmp(a[1], "draw")) { const int r = Draw(dll, atoi(a[3]), atoi(a[4]), n < 6); fflush(stdout); TerminateProcess(GetCurrentProcess(), r); }
    if (n > 3 && !strcmp(a[1], "make")) { const int r = Make(dll, atoi(a[3])); fflush(stdout); TerminateProcess(GetCurrentProcess(), r); }
    if (n > 3 && !strcmp(a[1], "cost")) { const int r = Cost(dll, atoi(a[3])); fflush(stdout); TerminateProcess(GetCurrentProcess(), r); }
    Rules();
    Memory();
    AllPrograms();
    Drawing(n > 1 ? a[1] : "d3d9.dll");
    puts("city_shader: ok");
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), 0);                                  // the device goes with the process
}
