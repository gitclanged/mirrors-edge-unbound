// Glass pieces: their shine fades instead of switching on and off.
// The pieces are not lit. Their white is a reflection looked up in one small cube picture, FX_TextureGeneric.cubemap.T_FX_CubeMap_Glint_Cubemap_01: half white, half
// black, with an edge about 3 degrees wide. A flat piece sees one point of it, so all of it is white or none, and pieces that lie on the floor face the same way and
// switch together when the camera moves. It looks as if they vanish. The picture is softened once, from the game's own file, when it is loaded.
#include "../core/script.h"
#include "../core/paths.h"
#include "character_light.h"
#include "glint.h"
#include <d3d9.h>

namespace {
float g_degrees;
using Init_t = void(__fastcall*)(void*, void*); Init_t oInit;
constexpr int kSource = 16, kSize = 32, kLevels = 4;                            // reads the 16 x 16 mip, makes 32, 16, 8, 4

bool Read(IDirect3DCubeTexture9* from, bool srgb, std::vector<glint::Colour>& faces) {
    DWORD level = 0; D3DSURFACE_DESC d{}; for (; level < from->GetLevelCount(); ++level) if (SUCCEEDED(from->GetLevelDesc(level, &d)) && d.Width == kSource) break;
    if (level == from->GetLevelCount() || d.Format != D3DFMT_DXT1) return false;
    faces.resize(6 * kSource * kSource);
    for (int f = 0; f < 6; ++f) {
        D3DLOCKED_RECT r; if (FAILED(from->LockRect((D3DCUBEMAP_FACES)f, level, &r, nullptr, D3DLOCK_READONLY))) return false;
        for (int y = 0; y < kSource; y += 4) for (int x = 0; x < kSource; x += 4)
            glint::Dxt1((const uint8_t*)r.pBits + y / 4 * r.Pitch + x * 2, &faces[f * kSource * kSource + y * kSource + x], kSource);
        from->UnlockRect((D3DCUBEMAP_FACES)f, level);
    }
    if (srgb) for (auto& c : faces) c = { glint::ToLinear(c.r), glint::ToLinear(c.g), glint::ToLinear(c.b) };
    return true;
}

IDirect3DCubeTexture9* Soften(IDirect3DCubeTexture9* from, bool srgb) {
    static std::vector<uint32_t> done; static bool doneSrgb;                    // the same picture comes back with every level
    if (done.empty() || doneSrgb != srgb) try {
        std::vector<glint::Colour> faces; if (!Read(from, srgb, faces)) return nullptr;
        const glint::Softener soft(faces.data(), kSource, g_degrees); done.clear(); doneSrgb = srgb;
        auto byte = [&](float v) { return (uint32_t)(std::clamp(srgb ? glint::FromLinear(v) : v, 0.f, 1.f) * 255 + .5f); };
        for (int f = 0; f < 6; ++f) for (int n = kSize, l = 0; l < kLevels; ++l, n /= 2) for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
            const glint::Colour c = soft.Texel(f, x, y, n); done.push_back(0xFF000000u | byte(c.r) << 16 | byte(c.g) << 8 | byte(c.b));
        }
    } catch (const std::exception&) {
        done.clear();
        static ub::MemoryWarning low; low("glass shine"); return nullptr;
    }
    IDirect3DDevice9* dev = nullptr; if (FAILED(from->GetDevice(&dev))) return nullptr;
    IDirect3DCubeTexture9* to = nullptr; const HRESULT hr = dev->CreateCubeTexture(kSize, kLevels, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &to, nullptr); dev->Release();
    if (FAILED(hr)) return nullptr;
    const uint32_t* p = done.data();
    for (int f = 0; f < 6; ++f) for (int n = kSize, l = 0; l < kLevels; ++l, n /= 2) {
        D3DLOCKED_RECT r; if (FAILED(to->LockRect((D3DCUBEMAP_FACES)f, l, &r, nullptr, 0))) { to->Release(); return nullptr; }
        for (int y = 0; y < n; ++y, p += n) memcpy((char*)r.pBits + y * r.Pitch, p, n * 4);
        to->UnlockRect((D3DCUBEMAP_FACES)f, l);
    }
    return to;
}

// FTextureCubeResource::InitRHI. +0x168 the UTextureCube, +0x14 the finished texture: {flags} of a wrapper with Direct3D's texture just before it.
void __fastcall Init(void* self, void* edx) {
    oInit(self, edx);
    void* owner = ub::At<void*>(self, 0x168); char* texture = ub::At<char*>(self, 0x14); if (!owner || !texture) return;
    char path[200]; ub::ObjectPath(owner, path, sizeof path);
    auto& held = *(IDirect3DCubeTexture9**)(texture - 4); if (!held) return;
    if (g_degrees <= 0 || !strstr(path, "T_FX_CubeMap_Glint_Cubemap_01")) {
        if (ub::Shared().captureCharacters) ub::character::TextureCreated(held, owner, path, 0);
        return;
    }
    LARGE_INTEGER a, b, f; QueryPerformanceCounter(&a); IDirect3DCubeTexture9* soft = Soften(held, *(uint32_t*)texture & 1); QueryPerformanceCounter(&b); QueryPerformanceFrequency(&f);
    if (soft) { held->Release(); held = soft; }
    if (ub::Shared().captureCharacters) ub::character::TextureCreated(held, owner, path, 0);
    ub::Log("glint: %s %s, %.1f ms", path, soft ? "softened" : "left as it is", (b.QuadPart - a.QuadPart) * 1e3 / f.QuadPart);
}

bool Early() {
    g_degrees = ub::CfgFloat("Graphics", "GlassShineSoftness", 40);
    ub::paths::Path file; ub::paths::Diagnostic(file, "CharDraws");
    return (g_degrees <= 0 && !file[0]) || ub::HookFn(0xE9FFD0, (void*)Init, (void**)&oInit, "\x6A\xFF\x68\x50\x2F\x9A\x01", 7, "cube textures");
}
} // namespace
UB_MODULE(glint, "GlassShine", Early, nullptr, nullptr, nullptr);
