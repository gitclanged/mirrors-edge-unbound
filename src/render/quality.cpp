// Graphics quality limits lifted beyond 2008 hardware caps, without touching the player's INI files.
//
// 1. Dynamic shadows: lifts the hardcoded 2048 atlas cap (0x1F6760C, read by 0xCEA480) to 4096,
//    raises MaxShadowResolution (2048), MinShadowResolution (128), ShadowTexelsPerPixel (3.5),
//    enables Branching PCF (GEngine+0x1A0 bit 0x10000; all 36 ps_3_0 shaders are in
//    RefShaderCache-PC-D3D-SM3.upk) when GEngine->RandomAngleTexture (+0x294) is loaded, and tunes
//    DepthBias (0.012) to match the higher resolution. Applied in memory on FSystemSettings::ApplyNewSettings
//    (0xB323C0), which runs right after INI loading and before render targets are created, and every frame.
// 2. Texture streaming: sets OnlyStreamInTextures=1 (keeps rendered textures & lightmaps at max mip for 300 s)
//    and EnableLightMapStreaming=0 (skips distance-based lightmap mip dropping). TextureReductionSettings
//    (read in 0x11C5E80) is intentionally untouched: disassembly proves the INI integer is dead on PC.
// 3. Selective negative mip bias (default 0, -2..0): tags normal colour UTexture2Ds that have mipmaps at creation time
//    (excluding normal maps, lightmaps, UI, render targets, depth, LUTs, and 1-mip textures) and applies
//    D3DSAMP_MIPMAPLODBIAS only to tagged FD3D9Texture2D samplers inside FD3D9DynamicRHI::SetSamplerState.
#include "../core/script.h"
#include "character_light.h"
#include <algorithm>
#include <cstring>

namespace {
constexpr uintptr_t kSystemSettings       = 0x01FFA718; // GSystemSettings (FSystemSettings)
constexpr uintptr_t kGEngine              = 0x01FF8B20; // GEngine (UEngine*)
constexpr uintptr_t kShadowAtlasCap       = 0x01F6760C; // .data cap checked in 0xCEA480 (stock 2048)
constexpr uintptr_t kEnableLightMapStream = 0x01F978C8; // EnableLightMapStreaming (read in 0x406970)
constexpr uint32_t  kMipBiasTagBit        = 0x80000000u;

// Switches & strengths (read at startup from [Graphics] in unbound.ini; restart required).
bool  g_shadowQuality          = true;
int   g_shadowAtlasRes         = 4096;
int   g_maxShadowRes           = 2048;
int   g_minShadowRes           = 128;
float g_shadowTexelsPerPixel   = 3.5f;
bool  g_shadowBranchingPCF     = true;
float g_shadowDepthBias        = 0.012f;
float g_shadowFilterRadius     = 2.0f;

bool  g_onlyStreamInTextures   = true;
bool  g_disableLightMapStream  = true;

bool  g_mipBiasEnabled         = true;
float g_mipBias                = -0.5f;
volatile uint32_t g_mipBiasBits = 0;

// Saved stock values from the player's INI so turning any switch off restores the exact original state.
bool  g_savedSettings          = false;
int   g_stockAtlasCap          = 2048;
int   g_stockMinShadowRes      = 32;
int   g_stockMaxShadowRes      = 1024;
float g_stockTexelsPerPixel    = 2.0f;
int   g_stockFilterBias        = 2;
int   g_stockOnlyStreamIn      = 0;
int   g_stockLightMapStream    = 1;

bool  g_savedEngine            = false;
bool  g_stockBranchingPCF      = false;
float g_stockDepthBias         = 0.02f;
float g_stockFilterRadius      = 2.0f;
bool  g_loggedBranchingSkip    = false;

// Pure filter used for mip bias tagging (also tested offline).
// UTexture flags (+0x3C): bit 0 = SRGB, bit 4 = CompressionNoMipmaps.
// CompressionSettings (+0x90): 0 = TC_Default, 1 = TC_Normalmap, 2 = TC_Displacementmap,
//   3 = TC_NormalmapAlpha, 4 = TC_Grayscale, 5 = TC_HighDynamicRange.
// LODGroup (+0x92): 0 World, 1 WorldNormalMap, 2 WorldSpecular, 3 Character, 4 CharacterNormalMap,
//   5 CharacterSpecular, 6 Weapon, 7 WeaponNormalMap, 8 WeaponSpecular, 9 Vehicle,
//   10 VehicleNormalMap, 11 VehicleSpecular, 12 Cinematic, 13 Effects, 14 Skybox,
//   15 UI, 16 LightAndShadowMap, 17 RenderTarget.
bool WantsMipBias(uint32_t texFlags, uint8_t comp, uint8_t lodGroup, int numMips) {
    bool srgb   = (texFlags & 0x01u) != 0;
    bool noMips = (texFlags & 0x10u) != 0;
    if (!srgb || noMips || numMips <= 1) return false;
    if (comp != 0 && comp != 5) return false;
    if (lodGroup >= 15) return false;
    if (lodGroup == 1 || lodGroup == 4 || lodGroup == 7 || lodGroup == 10) return false;
    return true;
}

uint32_t FloatBits(float v) {
    uint32_t u = 0;
    memcpy(&u, &v, sizeof u);
    return u;
}

// The crackle pattern on glass pieces is finer than a pixel and sparkles with every camera movement. Those textures get softer filtering instead.
constexpr uint32_t kGlassTagBit = 0x40000000u;
float g_glassSoftness = 1.5f; uint32_t g_glassBiasBits;
bool IsGlassPiece(const char* path) { return !_strnicmp(path, "FX_GlassEffects.", 16); }

void SyncMipBiasBits() {
    g_glassBiasBits = g_glassSoftness > 0 ? FloatBits(std::min(g_glassSoftness, 3.0f)) : 0u;
    float bias = std::clamp(g_mipBias, -2.0f, 0.0f);
    g_mipBiasBits = (g_mipBiasEnabled && bias != 0.0f) ? FloatBits(bias) : 0u;
}

void SyncEngineShadowSettings() {
    void* eng = ub::Global<void*>(kGEngine);
    if (!eng) return;
    if (!g_savedEngine) {
        g_savedEngine       = true;
        g_stockBranchingPCF = (ub::At<uint32_t>(eng, 0x1A0) & 0x10000u) != 0;
        g_stockFilterRadius = ub::At<float>(eng, 0x34C);
        g_stockDepthBias    = ub::At<float>(eng, 0x350);
    }
    if (g_shadowQuality) {
        bool canBranch = g_shadowBranchingPCF && ub::At<void*>(eng, 0x294) != nullptr;
        if (g_shadowBranchingPCF && !canBranch && !g_loggedBranchingSkip) {
            g_loggedBranchingSkip = true;
            ub::Log("quality: RandomAngleTexture missing (GEngine+0x294 == null), keeping Branching PCF off");
        }
        uint32_t& bits = ub::At<uint32_t>(eng, 0x1A0);
        if (canBranch) bits |= 0x10000u;
        else bits = (bits & ~0x10000u) | (g_stockBranchingPCF ? 0x10000u : 0u);
        ub::At<float>(eng, 0x34C) = std::clamp(g_shadowFilterRadius, 0.5f, 8.0f);
        ub::At<float>(eng, 0x350) = std::clamp(g_shadowDepthBias, 0.001f, 0.1f);
    } else {
        uint32_t& bits = ub::At<uint32_t>(eng, 0x1A0);
        if (g_stockBranchingPCF) bits |= 0x10000u; else bits &= ~0x10000u;
        ub::At<float>(eng, 0x34C) = g_stockFilterRadius;
        ub::At<float>(eng, 0x350) = g_stockDepthBias;
    }
}

using ApplySettings_t = void(__fastcall*)(void*, void*);
ApplySettings_t oApplySettings;
void __fastcall HookApplyNewSettings(void* self, void* edx) {
    if ((uintptr_t)self == kSystemSettings) {
        if (!g_savedSettings) {
            g_savedSettings       = true;
            g_stockAtlasCap       = ub::Global<int>(kShadowAtlasCap);
            g_stockMinShadowRes   = ub::At<int>(self, 0x78);
            g_stockMaxShadowRes   = ub::At<int>(self, 0x7C);
            g_stockTexelsPerPixel = ub::At<float>(self, 0x80);
            g_stockFilterBias     = ub::At<int>(self, 0x70);
            g_stockOnlyStreamIn   = ub::At<int>(self, 0x15C);
            g_stockLightMapStream = ub::Global<int>(kEnableLightMapStream);
        }

        if (g_shadowQuality) {
            int atlas = std::clamp(g_shadowAtlasRes, 2048, 8192);
            int maxR  = std::clamp(g_maxShadowRes, 512, atlas);
            int minR  = std::clamp(g_minShadowRes, 32, maxR);
            if (g_stockAtlasCap == 2048) ub::Global<int>(kShadowAtlasCap) = atlas;
            ub::At<int>(self, 0x78)   = minR;
            ub::At<int>(self, 0x7C)   = maxR;
            ub::At<float>(self, 0x80) = std::clamp(g_shadowTexelsPerPixel, 1.0f, 8.0f);
            if (g_shadowBranchingPCF && ub::At<int>(self, 0x70) < 2)
                ub::At<int>(self, 0x70) = 2;
        } else {
            ub::Global<int>(kShadowAtlasCap) = g_stockAtlasCap;
            ub::At<int>(self, 0x78)          = g_stockMinShadowRes;
            ub::At<int>(self, 0x7C)          = g_stockMaxShadowRes;
            ub::At<float>(self, 0x80)        = g_stockTexelsPerPixel;
            ub::At<int>(self, 0x70)          = g_stockFilterBias;
        }

        ub::At<int>(self, 0x15C)               = g_onlyStreamInTextures ? 1 : g_stockOnlyStreamIn;
        ub::Global<int>(kEnableLightMapStream) = g_disableLightMapStream ? 0 : g_stockLightMapStream;
        SyncEngineShadowSettings();
        SyncMipBiasBits();
    }
    oApplySettings(self, edx);
}

// ---- Selective mip bias tagging on texture creation (render thread, once per texture load)
using VoidThis_t = void(__fastcall*)(void*, void*);
VoidThis_t oInitRHI, oBeginUpdateMipCount;

struct TextureOwner { void* object; char path[160]; bool bias, glass; };
thread_local const TextureOwner* t_owner;

void WithOwner(VoidThis_t original, void* self, void* edx) {
    TextureOwner info{};
    if (void* o = self ? ub::At<void*>(self, 0x30) : nullptr) {
        info.object = o;
        ub::ObjectPath(o, info.path, sizeof info.path);
        info.glass = IsGlassPiece(info.path);
        info.bias = WantsMipBias(ub::At<uint32_t>(o, 0x3C), ub::At<uint8_t>(o, 0x90),
                                 ub::At<uint8_t>(o, 0x92), ub::At<int>(o, 0xEC));
    }
    const auto* previous = t_owner;
    t_owner = &info;
    original(self, edx);
    t_owner = previous;
}

void __fastcall HookInitRHI(void* self, void* edx) {
    WithOwner(oInitRHI, self, edx);
}

void __fastcall HookBeginUpdateMipCount(void* self, void* edx) {
    WithOwner(oBeginUpdateMipCount, self, edx);
}

// FD3D9DynamicRHI::CreateTexture2D (0x18B7B50): __thiscall, ret 0x1C (7 DWORDs).
using CreateTex2D_t = void*(__fastcall*)(void*, void*, void*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, void*);
CreateTex2D_t oCreateTex2D;
void* __fastcall HookCreateTexture2D(void* self, void* edx, void* outRef, uint32_t sx, uint32_t sy, uint32_t fmt, uint32_t numMips, uint32_t flags, void* bulk) {
    void* r = oCreateTex2D(self, edx, outRef, sx, sy, fmt, numMips, flags, bulk);
    if (r) {
        uint32_t* handle = *(uint32_t**)r; // points to FD3D9Texture2D + 0x0C (flags DWORD)
        if (handle) {
            uint32_t v = *handle & 3u;     // clear uninitialized bits 2..31
            if (t_owner && numMips > 1) {
                if (t_owner->glass) v |= kGlassTagBit;
                else if (t_owner->bias && (flags & 1u) != 0 && (flags & 0x106u) == 0) v |= kMipBiasTagBit;
            }
            // The RHI handle points at +0x0C. The live D3D9 texture is at +0x08.
            if (t_owner && t_owner->object && !(flags & 0x106u))
                ub::character::TextureCreated(((void**)handle)[-1], t_owner->object, t_owner->path, fmt);
            *handle = v;
        }
    }
    return r;
}

// FD3D9Texture2D wrapper ctor (0x18B7840): __thiscall, ret 0x0C (3 DWORDs). Used by render-target surfaces.
using Tex2DCtor_t = void*(__fastcall*)(void*, void*, uint32_t, uint32_t, void*);
Tex2DCtor_t oTex2DCtor;
void* __fastcall HookTex2DCtor(void* self, void* edx, uint32_t srgb, uint32_t dyn, void* d3dTex) {
    void* r = oTex2DCtor(self, edx, srgb, dyn, d3dTex);
    if (r) ub::At<uint32_t>(r, 0x0C) &= 3u;
    return r;
}

// Replaces 6 bytes at 0x18BA671 inside FD3D9DynamicRHI::SetSamplerState:
//   mov edx, [ebx + 0x20]   ; sampler->MipBias (0 or 'GET4')
//   mov edi, [edi + 0x10]   ; IDirect3DDevice9*
// Live registers: ebx = FD3D9SamplerState*, ebp = FD3D9Texture*, edi = FD3D9DynamicRHI*.
__declspec(naked) void MipBiasSite() {
    __asm {
        mov edx, dword ptr [ebx + 0x20]
        test edx, edx
        jnz done
        cmp dword ptr [ebx + 0x10], 0
        je done
        test ebp, ebp
        jz done
        cmp dword ptr [ebp], 0x01DBF59C
        jne done
        test dword ptr [ebp + 0x0C], 0x40000000
        jz other
        mov edx, dword ptr [g_glassBiasBits]
        jmp done
    other:
        test dword ptr [ebp + 0x0C], 0x80000000
        jz done
        mov edx, dword ptr [g_mipBiasBits]
    done:
        mov edi, dword ptr [edi + 0x10]
        ret
    }
}

bool Early() {
    g_shadowQuality         = ub::CfgBool ("Graphics", "ShadowQuality",            true);
    g_shadowAtlasRes        = ub::CfgInt  ("Graphics", "ShadowAtlasResolution",    4096);
    g_maxShadowRes          = ub::CfgInt  ("Graphics", "MaxShadowResolution",      2048);
    g_minShadowRes          = ub::CfgInt  ("Graphics", "MinShadowResolution",      128);
    g_shadowTexelsPerPixel  = ub::CfgFloat("Graphics", "ShadowTexelsPerPixel",     3.5f);
    g_shadowBranchingPCF    = ub::CfgBool ("Graphics", "ShadowBranchingPCF",       true);
    g_shadowDepthBias       = ub::CfgFloat("Graphics", "ShadowDepthBias",          0.012f);
    g_shadowFilterRadius    = ub::CfgFloat("Graphics", "ShadowFilterRadius",       2.0f);
    g_onlyStreamInTextures  = ub::CfgBool ("Graphics", "OnlyStreamInTextures",     true);
    g_disableLightMapStream = ub::CfgBool ("Graphics", "DisableLightMapStreaming", true);
    g_mipBiasEnabled        = ub::CfgBool ("Graphics", "MipBiasEnabled",           true);
    g_mipBias               = ub::CfgFloat("Graphics", "MipBias",                  0.0f);
    g_glassSoftness         = ub::CfgFloat("Graphics", "GlassSoftness",            1.5f);
    SyncMipBiasBits();

    bool ok = true;
    ok &= ub::HookFn(0x00B323C0, (void*)HookApplyNewSettings, (void**)&oApplySettings,
        "\x6A\xFF\x68\xD8\xD2\x96\x01", 7, "FSystemSettings::ApplyNewSettings");

    bool mipOk = true;
    mipOk &= ub::HookFn(0x00C04DC0, (void*)HookInitRHI, (void**)&oInitRHI,
        "\x6A\xFF\x68\x18\xCD\x97\x01", 7, "FTexture2DResource::InitRHI");
    mipOk &= ub::HookFn(0x00C050C0, (void*)HookBeginUpdateMipCount, (void**)&oBeginUpdateMipCount,
        "\x6A\xFF\x68\x50\xCD\x97\x01", 7, "FTexture2DResource::BeginUpdateMipCount");
    mipOk &= ub::HookFn(0x018B7B50, (void*)HookCreateTexture2D, (void**)&oCreateTex2D,
        "\x6A\xFF\x68\x73\x3C\xA3\x01", 7, "FD3D9DynamicRHI::CreateTexture2D");
    mipOk &= ub::HookFn(0x018B7840, (void*)HookTex2DCtor, (void**)&oTex2DCtor,
        "\x6A\xFF\x68\x48\x3B\xA3\x01", 7, "FD3D9Texture2D::ctor");
    if (mipOk) {
        uint8_t call[6] = { 0xE8, 0, 0, 0, 0, 0x90 };
        int32_t rel = (int32_t)((uintptr_t)MipBiasSite - (0x018BA671 + 5));
        memcpy(call + 1, &rel, 4);
        mipOk &= ub::PatchBytes(0x018BA671, call, "\x8B\x53\x20\x8B\x7F\x10", 6, "SetSamplerState mip bias");
    }
    return ok && mipOk;
}

void Ready() {
    SyncEngineShadowSettings();
    SyncMipBiasBits();
    void* eng = ub::Global<void*>(kGEngine);
    ub::Log("quality: shadows=%d (atlas=%d max=%d min=%d tpp=%.2f branchPCF=%d bias=%.4f radius=%.2f), "
            "onlyStreamIn=%d noLmStream=%d, mipBias=%d (%.2f)",
        (int)g_shadowQuality, ub::Global<int>(kShadowAtlasCap),
        ub::Global<int>(kSystemSettings + 0x7C), ub::Global<int>(kSystemSettings + 0x78),
        ub::Global<float>(kSystemSettings + 0x80),
        eng ? (int)((ub::At<uint32_t>(eng, 0x1A0) & 0x10000u) != 0) : 0,
        eng ? ub::At<float>(eng, 0x350) : 0.0f,
        eng ? ub::At<float>(eng, 0x34C) : 0.0f,
        ub::Global<int>(kSystemSettings + 0x15C),
        (int)(ub::Global<int>(kEnableLightMapStream) == 0),
        (int)g_mipBiasEnabled, g_mipBias);
}
} // namespace
UB_MODULE(quality, "Quality", Early, Ready, nullptr, nullptr);
