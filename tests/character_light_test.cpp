// No window, renderer or game. Optionally pass the original SM3 cache and a capture output file.
#define UB_CHARACTER_TEST
#include "../src/render/character_light.cpp"
#include "../src/harness/char_draws.cpp"
#include <cassert>
#include <vector>

namespace ub {
bool LevelReady(bool) { return false; }
}
namespace ub::character {
namespace {
// Exercise Created with a reused shader identity and the same size query DXVK supports.
struct Program {
    UINT length;
    HRESULT GetFunction(void* out, UINT* size) {
        assert(!out);
        *size = length;
        return length ? S_OK : E_FAIL;
    }
};

// Exercise the production CTAB reader on the original, uncompressed cache in memory.
void Cache(const char* file, Shader& vertex, Shader& pixel) {
    FILE* f = fopen(file, "rb");
    assert(f);
    fseek(f, 0, SEEK_END);
    std::vector<char> bytes(ftell(f));
    rewind(f);
    assert(fread(bytes.data(), 1, bytes.size(), f) == bytes.size());
    fclose(f);
    unsigned total = 0, sh = 0, bones = 0, acceptedPS = 0, acceptedVS = 0, complex = 0;
    for (size_t i = 12; i + 32 < bytes.size(); ++i) {
        if (bytes[i] != 'C' || memcmp(&bytes[i], "CTAB", 4)) continue;
        const DWORD* code = (const DWORD*)&bytes[i - 8];
        const UINT len = code[-1];
        assert(len <= bytes.size() - i + 8);
        Shader s;
        Inspect(s, code, len, true);
        ++total;
        sh += s.sh;
        bones += s.bones;
        if (s.hash == 0xAE54F20B) { assert(s.sh && !s.supported); ++complex; } // #442 uses transformed UVs
        if (s.hash == 0xC0BCF0EE) vertex = s;
        if (s.hash == 0x4F75AC58) pixel = s;
        if (!s.supported) continue;
        assert(s.bones != s.sh || (!s.sh && s.hash == 0x148E12E2));
        acceptedPS += s.sh;
        acceptedVS += !s.sh;
        if (s.sh) {
            assert(!strcmp(s.sampler[0], "SHBasisCubeTextures") && !strcmp(s.sampler[1], s.sampler[0]));
            assert(!strcmp(s.sampler[2], "Texture2D_0"));
        }
        Shader invalid;
        for (UINT n = 0; n < len; n += 4) {
            Inspect(invalid, code, n, false);
            assert(!invalid.supported);
        }
        std::vector<DWORD> broken(code, code + len / 4);
        broken[7] = ~0u;
        Inspect(invalid, broken.data(), len, true);
        assert(!invalid.supported);
        broken[7] = code[7];
        broken[10] ^= 1;
        Inspect(invalid, broken.data(), len, false);
        assert(!invalid.supported);
        Program program{len};
        Created(device, code, &program);
        assert(shaders.Find(&program) && shaders.Find(&program)->hash == s.hash);
        Created(device, broken.data(), &program);
        assert(!shaders.Find(&program));
        ub::Shared().captureCharacters = true;
        Created(device, code, &program);
        assert(!memcmp(shaders.Find(&program)->sampler, s.sampler, sizeof s.sampler));
        Created(device, broken.data(), &program);
        assert(!shaders.Find(&program)->supported);
        program.length = 0;
        Created(device, code, &program);
        assert(!shaders.Find(&program));
        ub::Shared().captureCharacters = false;
    }
    printf("SM3: %u programs, %u SH, %u bone, %u supported PS, %u supported VS, %u #442 rejected\n",
           total, sh, bones, acceptedPS, acceptedVS, complex);
    assert(total == 81575 && sh == 1271 && bones == 278 && complex);
    assert(vertex.supported && pixel.supported && acceptedPS >= 10 && acceptedVS == 4);
}

// Only the COM methods used by Indexed, Repeat and Record are available.
void* methods[119];
struct Fake { void** vt = methods; } gpu, original, replacement, skin, declaration, map, ao, occluded;
bool bindAO, expectAO;
DWORD rs[256], srgb;
unsigned calls, failures, refs;
float saved[4] = {3, 1, 4, 2}, param[4];
float expectedParams[4] = {1, 1, 0, 1};
void* bound;
D3DVERTEXELEMENT9 layout[] = {
    {0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
    {0, 12, D3DDECLTYPE_UBYTE4, 0, D3DDECLUSAGE_TANGENT, 0},
    {0, 16, D3DDECLTYPE_UBYTE4, 0, D3DDECLUSAGE_NORMAL, 0},
    {0, 20, D3DDECLTYPE_UBYTE4, 0, D3DDECLUSAGE_BLENDINDICES, 0},
    {0, 24, D3DDECLTYPE_UBYTE4N, 0, D3DDECLUSAGE_BLENDWEIGHT, 0},
    {0, 28, D3DDECLTYPE_FLOAT16_2, 0, D3DDECLUSAGE_TEXCOORD, 0},
    D3DDECL_END()
};
ULONG WINAPI Drop(void*) { return --refs; }
HRESULT WINAPI Decl(void*, D3DVERTEXELEMENT9* e, UINT* n) {
    memcpy(e, layout, sizeof layout); *n = unsigned(std::size(layout)); return S_OK;
}
D3DRESOURCETYPE WINAPI Type(void*) { return D3DRTYPE_TEXTURE; }
HRESULT WINAPI Desc(void*, UINT, D3DSURFACE_DESC* d) { d->Format = D3DFMT_DXT1; d->Width = d->Height = 1024; return S_OK; }
HRESULT WINAPI RS(void*, DWORD k, DWORD* out) { *out = rs[k]; return S_OK; }
HRESULT WINAPI SetRS(void*, DWORD k, DWORD v) {
    if (failures == 1 && v == D3DCMP_EQUAL) return E_FAIL;
    if (failures == 2 && v == 7) return E_FAIL;
    rs[k] = v; return S_OK;
}
HRESULT WINAPI GetTex(void*, UINT i, void** out) {
    *out = i == 2 ? &map : (i == 5 && bindAO ? &ao : nullptr);
    if (*out) ++refs;
    return S_OK;
}
HRESULT WINAPI Sampler(void*, UINT, DWORD, DWORD* val) { *val = srgb; return S_OK; }
HRESULT WINAPI GetDecl(void*, void** out) { ++refs; *out = &declaration; return S_OK; }
HRESULT WINAPI GetVS(void*, void** out) { ++refs; *out = &skin; return S_OK; }
HRESULT WINAPI GetPS(void*, void** out) { ++refs; *out = bound; return S_OK; }
HRESULT WINAPI SetPS(void*, void* s) {
    if (failures == 4 && s == &replacement) return E_FAIL;
    bound = s; return S_OK;
}
HRESULT WINAPI GetC(void*, UINT start, float* out, UINT n) {
    if (failures == 6) return E_FAIL;
    if (!start) { assert(n == 21); memset(out, 0, 21 * 16); out += 80; }
    memcpy(out, param, 16); return S_OK;
}
HRESULT WINAPI SetC(void*, UINT start, const float* in, UINT n) {
    assert(start == 20 && n == 1);
    if (failures == 3 && in[0] == 1) return E_FAIL;
    memcpy(param, in, 16); return S_OK;
}
HRESULT WINAPI DIP(void*, D3DPRIMITIVETYPE type, INT base, UINT min, UINT size, UINT start, UINT n) {
    assert(type == D3DPT_TRIANGLELIST && base == -4 && min == 6 && size == 200 && start == 12 && n == 90);
    if (++calls == 1) { assert(bound == &original); return S_FALSE; }
    assert(bound == (expectAO ? &occluded : &replacement) && calls == 2);
    assert(rs[D3DRS_COLORWRITEENABLE] == 7 && rs[D3DRS_ZFUNC] == D3DCMP_EQUAL);
    assert(!memcmp(param, expectedParams, sizeof param));
    return failures == 5 ? E_FAIL : S_OK;
}
void Run(unsigned expected) {
    calls = 0;
    DWORD mask = rs[D3DRS_COLORWRITEENABLE], depth = rs[D3DRS_ZFUNC];
    assert(Indexed(device, D3DPT_TRIANGLELIST, -4, 6, 200, 12, 90) == S_FALSE);
    assert(calls == expected && !refs && bound == &original && !memcmp(saved, param, sizeof param));
    assert(rs[D3DRS_COLORWRITEENABLE] == mask && rs[D3DRS_ZFUNC] == depth);
}
void Test(const char* cache, const char* log) {
    device = (IDirect3DDevice9*)&gpu;
    installed = true;
    Shader v{}, p{};
    v.bones = v.supported = p.sh = p.supported = true;
    p.hash = 0x4F75AC58;
    if (cache) Cache(cache, v, p);
    assert(Classify("CH_TKY_Crim_Fixer_1P.Female_1p_N", 1, 1, false) == Surface::Skin);
    assert(Classify("CH_TKY_Crim_Fixer_1P.Faith_Glove_N", 1, 0, false) == Surface::Glove);
    assert(Classify("CH_Faith_Cinematic.Faith_Cine_Lower_N", 1, 4, false) == Surface::Uniform);
    assert(Classify("CH_TKY_Crim_Fixer.Asia_Fixer_Upper_N", 1, 1, false) == Surface::Mixed);
    const char* swat = "CH_TKY_Cop_SWAT.T_TKY_Cop_SWAT_N";
    assert(Classify(swat, 0, 4, false) == Surface::Unknown && Classify(swat, 1, 0, true) == Surface::Unknown);
    assert(Classify("Other.T_TKY_Cop_SWAT_N", 1, 4, false) == Surface::Unknown);
    methods[2] = (void*)Drop; methods[4] = (void*)Decl; methods[10] = (void*)Type; methods[17] = (void*)Desc;
    methods[57] = (void*)SetRS; methods[58] = (void*)RS; methods[64] = (void*)GetTex; methods[68] = (void*)Sampler;
    methods[82] = (void*)DIP; methods[88] = (void*)GetDecl; methods[93] = (void*)GetVS; methods[95] = (void*)GetC;
    methods[107] = (void*)SetPS; methods[108] = (void*)GetPS; methods[109] = (void*)SetC; methods[110] = (void*)GetC;
    bound = &original;
    light = (IDirect3DPixelShader9*)&replacement;
    enabled = true; strength = 1;
    shaders.Put(&original) = p; shaders.Put(&skin) = v;
    memcpy(param, saved, sizeof saved);
    rs[D3DRS_ALPHABLENDENABLE] = rs[D3DRS_ZENABLE] = rs[D3DRS_BLENDOP] = 1;
    rs[D3DRS_SRCBLEND] = rs[D3DRS_DESTBLEND] = D3DBLEND_ONE;
    rs[D3DRS_COLORWRITEENABLE] = 15; rs[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
    current = {LightPass, 1, 12, 90, nullptr};
    Run(1);
    unsigned char owner[160]{};
    owner[0x90] = 1;
    TextureCreated(&map, owner, swat, 5); Run(2);
    swatLight = (IDirect3DPixelShader9*)&occluded;
    bindAO = true; Run(2);
    unsigned char aoOwner[160]{};
    aoOwner[0x92] = 3;
    TextureCreated(&ao, aoOwner, "CH_TKY_Cop_SWAT.T_TKY_Cop_SWAT_AO", 5);
    expectAO = true; Run(2);
    TextureDestroyed(&ao);
    expectAO = false; Run(2);
    bindAO = false;
    shaders.Find(&original)->hash = 0xAF39A468;
    expectedParams[0] = .68f; Run(2);
    expectedParams[0] = 1; shaders.Put(&original) = p;
    TextureCreated(&map, owner, "Other.T_TKY_Cop_SWAT_N", 5); Run(1);
    assert(!FindTexture(&map));
    TextureCreated(&map, owner, "CH_TKY_Crim_Fixer_1P.Faith_Glove_N", 5);
    expectedParams[1] = .8f; Run(2);
    owner[0x92] = 1;
    TextureCreated(&map, owner, "CH_TKY_Crim_Fixer_1P.Female_1p_N", 5);
    expectedParams[1] = 0; expectedParams[2] = 1; Run(2);
    // First-person arms and glove arrive CPU-skinned with three float2 UVs.
    shaders.Find(&skin)->bones = false;
    shaders.Find(&skin)->hash = 0x148E12E2;
    shaders.Find(&original)->hash = 0xF966A26E;
    Run(1);
    D3DVERTEXELEMENT9 backup[3];
    memcpy(backup, layout + 3, sizeof backup);
    for (BYTE i = 0; i < 3; ++i)
        layout[3 + i] = {0, WORD(20 + 8 * i), D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, i};
    Run(2);
    layout[5].Offset = 32; Run(1); layout[5].Offset = 36;
    shaders.Put(&original) = p; Run(1);
    shaders.Find(&original)->hash = 0xF966A26E;
    TextureCreated(&map, owner, "CH_TKY_Crim_Fixer.Asia_Fixer_Upper_N", 5);
    Run(1);
    memcpy(layout + 3, backup, sizeof backup);
    shaders.Put(&skin) = v; shaders.Put(&original) = p;
    expectedParams[2] = 0; Run(2);
    owner[0x92] = 0;
    expectedParams[1] = 1;
    ub::Shared().captureCharacters = true;
    TextureCreated(&map, owner, swat, 25); Run(1);
    TextureCreated(&map, owner, swat, 5);
    strength = 0; Run(1); strength = 1;
    shaders.Find(&original)->hash = 0x2B6A8D35;
    expectedParams[3] = 0; Run(2);
    expectedParams[3] = 1; shaders.Put(&original) = p;
    for (current.dpg = 1; current.dpg <= 3; ++current.dpg) Run(2);
    for (failures = 1; failures <= 6; ++failures) Run(failures == 5 ? 2 : 1);
    failures = 0;
    rs[D3DRS_COLORWRITEENABLE] = 7; rs[D3DRS_ZFUNC] = D3DCMP_EQUAL; Run(2);
    for (auto k : {D3DRS_ZWRITEENABLE, D3DRS_ALPHATESTENABLE, D3DRS_STENCILENABLE, D3DRS_FOGENABLE}) {
        rs[k] = 1; Run(1); rs[k] = 0;
    }
    rs[D3DRS_STENCILENABLE] = 1;
    rs[D3DRS_STENCILFUNC] = D3DCMP_EQUAL;
    rs[D3DRS_STENCILFAIL] = rs[D3DRS_STENCILZFAIL] = rs[D3DRS_STENCILPASS] = D3DSTENCILOP_KEEP;
    Run(2);
    rs[D3DRS_STENCILPASS] = D3DSTENCILOP_REPLACE; Run(1); rs[D3DRS_STENCILPASS] = D3DSTENCILOP_KEEP;
    rs[D3DRS_TWOSIDEDSTENCILMODE] = 1; Run(1); rs[D3DRS_TWOSIDEDSTENCILMODE] = 0;
    rs[D3DRS_DESTBLEND] = D3DBLEND_ZERO; Run(1); rs[D3DRS_DESTBLEND] = D3DBLEND_ONE;
    layout[3].Offset = 19; Run(1); layout[3].Offset = 20;
    srgb = 1; Run(1); srgb = 0;
    enabled = false; Run(1); enabled = true;
    current.first = 2; Run(1); current.first = 12;
    shaders.Put(&original) = {}; Run(1); shaders.Put(&original) = p;
    current.dpg = 1;
    limit = 1; phase.store(Armed); Run(2);
    ++ub::Shared().presents;
    current.pass = 0x01C548D8; Run(1); Run(1);
    current.pass = LightPass; Run(2); Run(2);
    ++ub::Shared().presents; Run(2);
    assert(phase.load() == Complete && used == 2 && misses == 2 && hits == 2);
    assert(rows[0].reason && !rows[1].reason && !strcmp(rows[1].bindings[2].texture.path, swat));
    assert(rows[1].bindings[2].format == D3DFMT_DXT1 && rows[1].constants[1][20][2] == 4);
    if (log && ub::paths::Wide(path, log)) Write();
    TextureDestroyed(&map); Run(1);
    refs = 2;
    Release();
    assert(!refs && !device && !light && !swatLight && !shaders.Find(&original));
    puts("character light recognition, replay, state restoration and capture passed");
}
} // namespace
} // namespace ub::character

int main(int argc, char** argv) {
    ub::character::Test(argc > 1 ? argv[1] : nullptr, argc > 2 ? argv[2] : nullptr);
}
