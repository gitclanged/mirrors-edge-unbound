// Repeat an opaque character's SH draw while the engine still owns the entire mesh state.
#include "character_light.h"
#ifndef UB_CHARACTER_TEST
#include "shaders/character_light.h"
#include "shaders/character_swat.h"
#endif
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ub::character {
namespace {
bool installed;
std::atomic<bool> enabled;
float strength;
IDirect3DDevice9* device;
IDirect3DPixelShader9* light;
IDirect3DPixelShader9* swatLight;
thread_local Section current;

// Bounded render-thread tables. A collision can evict a record, never alias another
// object. Keep the keys separate so an ordinary run touches few capture-only pages.
template<class T, unsigned N> struct Registry {
    void* keys[N];
    T values[N];
    unsigned Slot(void* key, bool insert) {
        const unsigned h = (unsigned(uintptr_t(key) >> 3) * 2654435761u) >> 16;
        unsigned free = N;
        for (unsigned i = 0; i < 16; ++i) {
            unsigned k = (h + i) & (N - 1);
            if (keys[k] == key) return k;
            if (!keys[k] && free == N) free = k;
        }
        return insert ? (free == N ? h & (N - 1) : free) : N;
    }
    T* Find(void* key) {
        unsigned i = key ? Slot(key, false) : N;
        return i == N ? nullptr : &values[i];
    }
    void Erase(void* key) {
        unsigned i = key ? Slot(key, false) : N;
        if (i < N) keys[i] = nullptr;
    }
    T& Put(void* key) {
        unsigned i = Slot(key, true);
        keys[i] = key;
        return values[i];
    }
};
Registry<Shader, 4096> shaders;
Registry<Texture, 8192> textures;

// Material instances in the cooked character packages. Some known normals have
// group World (even SWAT and the glove). Shared skin/cloth atlases get fill only.
Surface Classify(const char* path, unsigned compression, unsigned group, bool srgb) {
    if (srgb || (compression != 1 && compression != 3) || (group != 0 && group != 1 && group != 4))
        return Surface::Unknown;
    static constexpr struct { const char* name; Surface surface; } known[] = {
        {"CH_TKY_Cop_SWAT.T_TKY_Cop_SWAT_N", Surface::Uniform},
        {"CH_TKY_Cop_SWAT.T_TKY_Cop_SWAT_Sniper_N", Surface::Uniform},
        {"CH_TKY_Cop_Heavy.T_TKY_Cop_SWAT_N", Surface::Uniform},
        {"CH_TKY_Cop_Patrol.T_TKY_CopPatrol_01_N", Surface::Uniform},
        {"CH_TKY_Cop_Patrol.patrol_V2_N", Surface::Skin},
        {"CH_TKY_Cop_Patrol.patrol_V3_N", Surface::Skin},
        {"CH_TKY_Cop_Patrol.patrol_V4_N", Surface::Skin},
        {"CH_TKY_Cop_Patrol_Female.T_CopPatrolFemale_01_N", Surface::Mixed},
        {"CH_TKY_Cop_Riot.T_TKY_CopRiot_01_N", Surface::Uniform},
        {"CH_TKY_Cop_Riot.T_TKY_CopRiot_02_N", Surface::Uniform},
        {"CH_TKY_Cop_Riot.T_TKY_CopRiot_03_N", Surface::Uniform},
        {"CH_TKY_Cop_Pursuit.T_CopPursuit01_N", Surface::Uniform},
        {"CH_TKY_Cop_Pursuit_V2.T_CopPursuit01_V2_N", Surface::Uniform},
        {"CH_TKY_Cop_Pursuit_Female.TKY_CopPursuitFemale_01_N", Surface::Uniform},
        {"CH_TKY_Cop_Support.T_TKY_CopSupport_01_N", Surface::Uniform},
        {"CH_TKY_Crim_Fixer_1P.Female_1p_N", Surface::Skin},
        {"CH_TKY_Crim_Fixer_1P.Faith_Glove_N", Surface::Glove},
        {"CH_Faith_Cinematic.Faith_Cine_Lower_N", Surface::Uniform},
        {"CH_TKY_Crim_Fixer.Asia_Fixer_Lower_N", Surface::Uniform},
        {"CH_TKY_Crim_Fixer.Asia_Fixer_Upper_N", Surface::Mixed},
        {"CH_TKY_Crim_Fixer.Faith_Body_N", Surface::Skin},
    };
    for (const auto& item : known) if (!_stricmp(path, item.name)) return item.surface;
    return Surface::Unknown;
}

void __fastcall DestroyTexture(void* self, void*) {
    TextureDestroyed(At<void*>(self, 8));
    ((void(__thiscall*)(void*))0x018B7A30)(self);
}

void Release() {
    if (swatLight) swatLight->Release();
    swatLight = nullptr;
    if (light) light->Release();
    light = nullptr;
    device = nullptr;
    memset(shaders.keys, 0, sizeof shaders.keys);
    memset(textures.keys, 0, sizeof textures.keys);
}
void __fastcall DestroyRHI(void* self, void*) {
    Release();
    ((void(__thiscall*)(void*))0x018B04A0)(self);
}

// Original SM3 bytecode, including CTAB. Only allow material permutations whose
// instructions use direct RGB normal decoding at UV0, with this exact basis.
bool KnownPixelShader(uint32_t hash) {
    switch (hash) {
    case 0x4F75AC58: // Generic_CharMaterial_SH, DXVK #616
    case 0xF439BF92: // Generic_CharMaterial
    case 0x985316AA: // Simple
    case 0x2B6A8D35: // LOD1
    case 0x8C838ABD: // LOD2
    case 0xF966A26E: // skinJocTest3_SH, DXVK #574 (also the first-person glove)
    case 0x777695CC: // skinJocTest3 and Generic_Diff_Spec_Norm
    case 0xAF39A468: // Fixer_1P.M_SHtest, DXVK #569
    case 0xCFA2FA54: // Cloth_SH
    case 0xFAB03E4C: // Cloth
        return true;
    default: return false;
    }
}
uint32_t Hash(const void* bytes, UINT size) {
    uint32_t h = 2166136261u;
    for (UINT i = 0; i < size; ++i) h = (h ^ ((const uint8_t*)bytes)[i]) * 16777619u;
    return h;
}

// CTAB offsets start immediately after the FourCC. Never walk arbitrary tokens
// or strings past the length returned by GetFunction.
void Inspect(Shader& out, const DWORD* code, UINT size, bool names) {
    out.bones = out.sh = out.supported = false;
    out.hash = Hash(code, size);
    if (names) memset(out.sampler, 0, sizeof out.sampler);
    if (size < 44 || size % 4 || code[size / 4 - 1] != D3DSIO_END ||
        (code[1] & 0xffff) != D3DSIO_COMMENT || code[2] != MAKEFOURCC('C','T','A','B')) return;
    const UINT words = code[1] >> 16;
    if (words < 8 || words > size / 4 - 3) return;
    const char* t = (const char*)(code + 3);
    const UINT bytes = words * 4 - 4, n = code[6], start = code[7];
    if (code[3] != 28 || code[5] != code[0] || start > bytes || n > (bytes - start) / 20) return;
    bool normal = false, sh = false, matrix = false, camera = false;
    for (UINT j = 0; j < n; ++j) {
        const char* p = t + start + j * 20;
        const UINT offset = At<uint32_t>(p, 0), set = At<uint16_t>(p, 4);
        const UINT slot = At<uint16_t>(p, 6), count = At<uint16_t>(p, 8);
        if (offset >= bytes || !memchr(t + offset, 0, bytes - offset)) return;
        const char* name = t + offset;
        if (set == 3 && slot < 16 && count <= 16 - slot) {
            if (names) for (UINT k = 0; k < count; ++k) strncpy_s(out.sampler[slot + k], name, _TRUNCATE);
            if (slot == 0 && count == 2 && !strcmp(name, "SHBasisCubeTextures")) out.sh = true;
            if (slot == 2 && count == 1 && !strcmp(name, "Texture2D_0")) normal = true;
        } else if (set == 2) {
            if (slot == 2 && count == 7 && !strcmp(name, "WorldIncidentLighting")) sh = true;
            if (slot == 9 && count == 3 && !strcmp(name, "LocalToWorldMatrix")) matrix = true;
            if (slot == 5 && count == 225 && !strcmp(name, "BoneMatrices")) out.bones = true;
            if (slot == 4 && count == 1 && !strcmp(name, "CameraPosition")) camera = true;
        }
    }
    if (code[0] == D3DPS_VERSION(3, 0))
        out.supported = out.sh && normal && sh && matrix && KnownPixelShader(out.hash);
    if (code[0] == D3DVS_VERSION(3, 0)) {
        // Faith's foreground mesh arrives already skinned. This VS emits the same
        // packed basis, UV0 and tangent-space view as the three GPU permutations.
        out.supported = camera && (out.bones ?
            (out.hash == 0xC0BCF0EE || out.hash == 0x843D6A13 || out.hash == 0x062A733E) : out.hash == 0x148E12E2);
    }
}

template<class S> void Created(IDirect3DDevice9* d, const DWORD* code, S* shader) {
    if (!installed || !shader) return;
    if (device != d) {
        if (device) Release();
        device = d;
#ifndef UB_CHARACTER_TEST
        HRESULT hr = d->CreatePixelShader((const DWORD*)g_sh_character_light, &light);
        if (FAILED(hr)) Log("SKIP CharacterLight: CreatePixelShader %08lX", hr);
        hr = d->CreatePixelShader((const DWORD*)g_sh_character_swat, &swatLight);
        if (FAILED(hr)) Log("SKIP CharacterLight SWAT occlusion: CreatePixelShader %08lX", hr);
#endif
    }
    // A COM address can be reused even for a different, unsupported permutation.
    UINT size = 0;
    shaders.Erase(shader);
    if (FAILED(shader->GetFunction(nullptr, &size)) || !size || size > 65536) return;
    if (ub::Shared().captureCharacters) Inspect(shaders.Put(shader), code, size, true);
    else {
        Shader s;
        Inspect(s, code, size, false);
        if (s.supported) {
            Shader& entry = shaders.Put(shader);
            entry.hash = s.hash;
            entry.bones = s.bones;
            entry.sh = s.sh;
            entry.supported = true;
        }
    }
}
HRESULT WINAPI CreateVS(IDirect3DDevice9* d, const DWORD* code, IDirect3DVertexShader9** out) {
    HRESULT hr = d->CreateVertexShader(code, out);
    if (SUCCEEDED(hr)) Created(d, code, *out);
    return hr;
}
HRESULT WINAPI CreatePS(IDirect3DDevice9* d, const DWORD* code, IDirect3DPixelShader9** out) {
    HRESULT hr = d->CreatePixelShader(code, out);
    if (SUCCEEDED(hr)) Created(d, code, *out);
    return hr;
}

// Only the dynamic skeletal proxy uses this call site. Preserve nested submissions
// and all seven caller-cleaned arguments even though the callee uses only two.
using SubmitFn = void(__cdecl*)(void*, void*, void*, void*, void*, void*, unsigned);
void __cdecl Submit(void* pdi, void* mesh, void* a, void* b, void* c, void* owner, unsigned flag) {
    Section saved = current;
    current = { At<uintptr_t>(pdi, 0), (At<unsigned>(mesh, 0xCC) >> 9) & 7,
                At<unsigned>(mesh, 0xB0), At<unsigned>(mesh, 0xB4), At<void*>(mesh, 0x18) };
    ((SubmitFn)0x00BB93B0)(pdi, mesh, a, b, c, owner, flag);
    current = saved;
}

bool Skinned(const D3DVERTEXELEMENT9* elements, UINT count, bool bones) {
    unsigned found = 0;
    for (UINT i = 0; i < count; ++i) {
        const auto& e = elements[i];
        if (!bones && !e.Method && e.Stream == 0 && e.Usage == D3DDECLUSAGE_TEXCOORD && e.Type == D3DDECLTYPE_FLOAT2) {
            if (e.UsageIndex == 0 && e.Offset == 20) found |= 8;
            if (e.UsageIndex == 1 && e.Offset == 28) found |= 16;
            if (e.UsageIndex == 2 && e.Offset == 36) found |= 32;
        }
        if (e.Stream != 0 || e.UsageIndex || e.Method) continue;
        if (e.Usage == D3DDECLUSAGE_POSITION && e.Offset == 0 && e.Type == D3DDECLTYPE_FLOAT3) found |= 1;
        if (e.Usage == D3DDECLUSAGE_TANGENT && e.Offset == 12 && e.Type == D3DDECLTYPE_UBYTE4) found |= 2;
        if (e.Usage == D3DDECLUSAGE_NORMAL && e.Offset == 16 && e.Type == D3DDECLTYPE_UBYTE4) found |= 4;
        if (!bones) continue;
        if (e.Usage == D3DDECLUSAGE_BLENDINDICES && e.Offset == 20 && e.Type == D3DDECLTYPE_UBYTE4) found |= 8;
        if (e.Usage == D3DDECLUSAGE_BLENDWEIGHT && e.Offset == 24 && e.Type == D3DDECLTYPE_UBYTE4N) found |= 16;
        if (e.Usage == D3DDECLUSAGE_TEXCOORD && e.Offset == 28 &&
            (e.Type == D3DDECLTYPE_FLOAT16_2 || e.Type == D3DDECLTYPE_FLOAT2)) found |= 32;
    }
    return found == 63;
}
bool HasSkin(IDirect3DDevice9* d, bool bones) {
    IDirect3DVertexDeclaration9* decl = nullptr;
    if (FAILED(d->GetVertexDeclaration(&decl)) || !decl) return false;
    D3DVERTEXELEMENT9 elements[MAXD3DDECLLENGTH + 1];
    UINT count = MAXD3DDECLLENGTH + 1;
    bool ok = SUCCEEDED(decl->GetDeclaration(elements, &count)) && Skinned(elements, count, bones);
    decl->Release();
    return ok;
}

const char* Check(IDirect3DDevice9* d, const Draw& draw, const Shader* vs, const Shader* ps, States& states, Surface& surface) {
    if (current.pass != LightPass) return "pass";
    if (!ps || !ps->sh) return "not-SH";
    if (!ps->supported) return "SH-layout";
    if (!vs || !vs->supported) return "VS-layout";
    if (draw.type != D3DPT_TRIANGLELIST || current.first != draw.first || current.triangles != draw.count) return "section";
    if (!HasSkin(d, vs->bones)) return "declaration";
    IDirect3DBaseTexture9* tex = nullptr;
    if (FAILED(d->GetTexture(2, &tex)) || !tex) return "missing-normal";
    const Texture* meta = FindTexture(tex);
    if (meta) surface = meta->surface;
    tex->Release();
    if (surface == Surface::Unknown) return "unknown-normal";
    if (!vs->bones && (ps->hash != 0xF966A26E || (surface != Surface::Skin && surface != Surface::Glove)))
        return "CPU-material";
    DWORD srgb = 0;
    if (FAILED(d->GetSamplerState(2, D3DSAMP_SRGBTEXTURE, &srgb)) || srgb) return "nonlinear-normal";
    if (!states.Read(d) || !states.Eligible()) return "states";
    return nullptr;
}

const char* Repeat(IDirect3DDevice9* d, const Draw& draw, IDirect3DPixelShader9* original,
                   const States& states, Surface surface, uint32_t hash) {
    const float cloth = surface == Surface::Glove ? .8f : surface == Surface::Uniform ? 1.f : 0.f;
    // The older generic and LOD1 materials use s3 as a mask, s5 or s4 as colour.
    const bool diffuse = hash != 0xF439BF92 && hash != 0x2B6A8D35;
    // The first-person lower body shares one atlas across white trousers and
    // near-black rubber. Keep the shoes dark even under a bright sky.
    const float amount = hash == 0xAF39A468 ? strength * .68f : strength;
    const float parameters[] = {amount, cloth, surface == Surface::Skin ? 1.f : 0.f, diffuse ? 1.f : 0.f};
    IDirect3DPixelShader9* effect = light;
    if (swatLight && hash == 0x4F75AC58 && surface == Surface::Uniform) {
        IDirect3DBaseTexture9* tex = nullptr;
        if (SUCCEEDED(d->GetTexture(5, &tex)) && tex) {
            const Texture* meta = FindTexture(tex);
            if (meta && meta->occlusion) effect = swatLight;
            tex->Release();
        }
    }
    float saved[4];
    if (FAILED(d->GetPixelShaderConstantF(20, saved, 1))) return "read-error";
    // 00C39C80 -> 018B5340 can select LESSEQUAL. Narrow it to the actual
    // opaque surface. Never touch the depth in scene alpha, even with separate blending.
    bool depth = states.func != D3DCMP_EQUAL, alpha = (states.mask & D3DCOLORWRITEENABLE_ALPHA) != 0;
    bool ok = (!depth || SUCCEEDED(d->SetRenderState(D3DRS_ZFUNC, D3DCMP_EQUAL))) &&
              (!alpha || SUCCEEDED(d->SetRenderState(D3DRS_COLORWRITEENABLE, 7))) &&
              SUCCEEDED(d->SetPixelShaderConstantF(20, parameters, 1)) && SUCCEEDED(d->SetPixelShader(effect)) &&
              SUCCEEDED(draw.Issue(d));
    bool restored = SUCCEEDED(d->SetPixelShader(original));
    restored &= SUCCEEDED(d->SetPixelShaderConstantF(20, saved, 1));
    if (alpha) restored &= SUCCEEDED(d->SetRenderState(D3DRS_COLORWRITEENABLE, states.mask));
    if (depth) restored &= SUCCEEDED(d->SetRenderState(D3DRS_ZFUNC, states.func));
    return !restored ? "restore-error" : ok ? "drawn" : "draw-error";
}

HRESULT WINAPI Indexed(IDirect3DDevice9* d, D3DPRIMITIVETYPE type, INT base, UINT min,
                       UINT vertices, UINT first, UINT count) {
    const Draw draw{type, base, min, vertices, first, count};
    const HRESULT hr = draw.Issue(d);
    if (!installed || FAILED(hr)) return hr;
    bool recording = ub::Shared().captureCharacters && Recording();
    bool active = current.pass == LightPass && d == device && light && strength > 0 &&
                  enabled.load(std::memory_order_relaxed);
    if (!active && !recording) return hr;

    IDirect3DPixelShader9* pixel = nullptr;
    d->GetPixelShader(&pixel);
    const Shader* ps = shaders.Find(pixel);
    if (recording || (ps && ps->supported)) {
        IDirect3DVertexShader9* vertex = nullptr;
        d->GetVertexShader(&vertex);
        const Shader* vs = shaders.Find(vertex);
        if (vertex) vertex->Release();
        if (current.pass || (vs && vs->bones)) {
            States states{};
            Surface surface = Surface::Unknown;
            const char* reason = Check(d, draw, vs, ps, states, surface);
            const char* result = reason ? "stock" : !active ? "off" : Repeat(d, draw, pixel, states, surface, ps->hash);
            if (recording) Record(d, current, draw, vs, ps, reason, result, surface);
        }
    }
    if (pixel) pixel->Release();
    return hr;
}

// Replace the instruction fetching the COM method, keeping the original call and
// stdcall argument stack. HarnessSlow's timers on the RHI entry points still work.
void Method(uint8_t (&bytes)[6], uintptr_t fn) {
    bytes[0] = 0xB8; // mov eax, imm32
    memcpy(bytes + 1, &fn, 4);
    bytes[5] = 0x90;
}
bool Early() {
    enabled.store(CfgBool("Graphics", "CharacterLight", true));
    strength = CfgFloat("Graphics", "CharacterLightStrength", 1);
    strength = std::isfinite(strength) ? std::clamp(strength, 0.f, 2.f) : 1.f;
    uint8_t vs[6], ps[6], dip[6];
    Method(vs, uintptr_t(CreateVS));
    Method(ps, uintptr_t(CreatePS));
    Method(dip, uintptr_t(Indexed));
    installed = PatchCall(0x018B14C3, 0x018B04A0, (void*)DestroyRHI, "character RHI release") &&
        PatchCall(0x018B8193, 0x018B7A30, (void*)DestroyTexture, "character texture release") &&
        PatchBytes(0x018B6D86, vs, "\x8B\x81\x6C\x01\x00\x00", 6, "character VS creation") &&
        PatchBytes(0x018B6E46, ps, "\x8B\x81\xA8\x01\x00\x00", 6, "character PS creation") &&
        PatchCall(0x00D2B023, 0x00BB93B0, (void*)Submit, "character section") &&
        PatchBytes(0x018BAC3F, dip, "\x8B\x81\x48\x01\x00\x00", 6, "character indexed draw");
    return installed;
}
void Ready() {
    RegisterMenuSetting("Graphics", "CharacterLight", [](const char* v) {
        enabled.store(*v != '0');
        Log("CharacterLight: live %d", int(enabled.load()));
    });
    Log("CharacterLight: %d, strength %.2f", int(enabled.load()), strength);
}
} // namespace

bool States::Read(IDirect3DDevice9* d) {
    return SUCCEEDED(d->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend)) &&
           SUCCEEDED(d->GetRenderState(D3DRS_SRCBLEND, &src)) &&
           SUCCEEDED(d->GetRenderState(D3DRS_DESTBLEND, &dst)) &&
           SUCCEEDED(d->GetRenderState(D3DRS_BLENDOP, &op)) &&
           SUCCEEDED(d->GetRenderState(D3DRS_ZENABLE, &z)) &&
           SUCCEEDED(d->GetRenderState(D3DRS_ZWRITEENABLE, &write)) &&
           SUCCEEDED(d->GetRenderState(D3DRS_ZFUNC, &func)) &&
           SUCCEEDED(d->GetRenderState(D3DRS_COLORWRITEENABLE, &mask)) &&
           SUCCEEDED(d->GetRenderState(D3DRS_ALPHATESTENABLE, &test)) &&
           SUCCEEDED(d->GetRenderState(D3DRS_STENCILENABLE, &stencil)) &&
           SUCCEEDED(d->GetRenderState(D3DRS_FOGENABLE, &fog)) &&
           (!stencil || (SUCCEEDED(d->GetRenderState(D3DRS_STENCILFUNC, &stencilFunc)) &&
                         SUCCEEDED(d->GetRenderState(D3DRS_STENCILFAIL, &fail)) &&
                         SUCCEEDED(d->GetRenderState(D3DRS_STENCILZFAIL, &zfail)) &&
                         SUCCEEDED(d->GetRenderState(D3DRS_STENCILPASS, &pass)) &&
                         SUCCEEDED(d->GetRenderState(D3DRS_TWOSIDEDSTENCILMODE, &twoSided))));
}
bool States::Eligible() const {
    // 0103E3A0 constructs the light pass's read-only stencil test. Leave its
    // reference and masks in force. Never repeat a draw that can modify stencil.
    const bool readOnly = !stencil || (!twoSided && stencilFunc == D3DCMP_EQUAL &&
        fail == D3DSTENCILOP_KEEP && zfail == D3DSTENCILOP_KEEP && pass == D3DSTENCILOP_KEEP);
    return blend && src == D3DBLEND_ONE && dst == D3DBLEND_ONE && op == D3DBLENDOP_ADD &&
           z == D3DZB_TRUE && !write && (func == D3DCMP_EQUAL || func == D3DCMP_LESSEQUAL) &&
           (mask == 7 || mask == 15) && !test && readOnly && !fog;
}

void TextureCreated(void* texture, const void* owner, const char* path, unsigned format) {
    if (!installed || !texture) return;
    uint8_t comp = At<uint8_t>(owner, 0x90), group = At<uint8_t>(owner, 0x92);
    // RHI passes EPixelFormat as a byte. Only PF_DXT1 normals were verified.
    Surface surface = (format & 255) == 5 ? Classify(path, comp, group, (At<unsigned>(owner, 0x3C) & 1) != 0) : Surface::Unknown;
    bool occlusion = (format & 255) == 5 && !comp && group == 3 && path && !_stricmp(path, "CH_TKY_Cop_SWAT.T_TKY_Cop_SWAT_AO");
    if (!ub::Shared().captureCharacters && surface == Surface::Unknown && !occlusion) {
        textures.Erase(texture);
        return;
    }
    Texture& t = textures.Put(texture);
    t.surface = surface;
    t.occlusion = occlusion;
    t.compression = comp;
    t.group = group;
    if (ub::Shared().captureCharacters) strncpy_s(t.path, path, _TRUNCATE);
}
void TextureDestroyed(void* texture) { textures.Erase(texture); }
const Texture* FindTexture(void* texture) { return textures.Find(texture); }
UB_MODULE(characterLight, "CharacterLight", Early, Ready, nullptr, nullptr);
} // namespace ub::character
