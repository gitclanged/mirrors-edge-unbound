#pragma once
// Shared by the optional Speed and Graphics parts. Default-pool replacements
// keep the engine's wrappers and aliases intact. Commit again to swap back.
#include "../core/core.h"
#include <algorithm>
#include <d3d9.h>

namespace supersampling {
bool InstallViews(void* callback);
bool InstallPost(void* callback, void** original);
using ub::At;
using ub::Global;
constexpr uintptr_t targets = 0x1FFCBF8;
constexpr D3DFORMAT intz = D3DFORMAT(MAKEFOURCC('I','N','T','Z'));

struct Size {
    UINT w, h;
    bool operator==(const Size&) const = default;
    Size Scaled(int n) const { return {(w * n + 50) / 100, (h * n + 50) / 100}; }
    Size Half() const { return {w / 2, h / 2}; }
    Size Filter() const { return {w / 4 + 2, h / 4 + 2}; }
};
inline void Dimensions(void* self, Size s) {
    // Same four pairs as FSceneRenderTargets::Allocate at CE8B9B.
    At<Size>(self, 0x24) = s;
    At<Size>(self, 0x30) = s.Filter();
    At<Size>(self, 0x3C) = At<Size>(self, 0x48) = s.Half();
}

// The interface handles point 12 bytes into the wrappers. The surface
// can own a separate write texture, share its read texture or have just
// a multisampled surface. Resolve swaps the wrappers, so keep every link.
struct Texture {
    uintptr_t table;
    int refs;
    IDirect3DTexture9* object;
    unsigned flags;
};
struct Surface {
    uintptr_t table;
    int refs;
    IDirect3DSurface9* level;
    Texture* read;
    void* cube;
    Texture* write;
    void* extra;
    void* link;
};
static_assert(offsetof(Surface, read) == 12 && offsetof(Texture, flags) == 12);

template<class T> struct Changes {
    struct Pair { T** slot; T* replacement; } entries[24]{};
    unsigned count = 0;

    T** Add(T** slot) {
        if (count == _countof(entries)) return nullptr;
        auto& pair = entries[count++];
        pair.slot = slot;
        return &pair.replacement;
    }
    T* Find(T** slot) const {
        for (unsigned i = 0; i < count; ++i)
            if (entries[i].slot == slot) return entries[i].replacement;
        return nullptr;
    }
    void Commit() {
        for (unsigned i = 0; i < count; ++i)
            std::swap(*entries[i].slot, entries[i].replacement);
    }
    ~Changes() {
        for (unsigned i = 0; i < count; ++i)
            if (entries[i].replacement) entries[i].replacement->Release();
    }
};

struct Replacement {
    IDirect3DDevice9* device;
    Changes<IDirect3DTexture9> textures;
    Changes<IDirect3DSurface9> surfaces;
    uint64_t bytes = 0;
    unsigned current = 0;

    void Count(Size size, const D3DSURFACE_DESC& d) {
        // Approximate payload, excluding alignment and driver metadata.
        unsigned bpp = d.Format == D3DFMT_A16B16G16R16F || d.Format == D3DFMT_A16B16G16R16 ||
                       d.Format == D3DFMT_G32R32F ? 8 : 4;
        bytes += uint64_t(size.w) * size.h * bpp * std::max(1u, UINT(d.MultiSampleType));
    }
    bool MakeTexture(Texture* t, Size old, Size size) {
        if (!t) return true;
        if (t->table != 0x1DBF59C || !t->object) return false;
        if (textures.Find(&t->object)) return true;
        D3DSURFACE_DESC d{};
        if (t->object->GetLevelCount() != 1 || FAILED(t->object->GetLevelDesc(0, &d)) ||
            d.Width != old.w || d.Height != old.h || d.Pool != D3DPOOL_DEFAULT ||
            !(d.Usage & (D3DUSAGE_DEPTHSTENCIL | D3DUSAGE_RENDERTARGET))) return false;
        Count(size, d);
        auto out = textures.Add(&t->object);
        return out && SUCCEEDED(device->CreateTexture(size.w, size.h, 1, d.Usage, d.Format,
                                                       D3DPOOL_DEFAULT, out, nullptr)) && *out;
    }

    bool Target(void* self, unsigned offset, Size old, Size size, bool optional = false) {
        current = offset;
        auto handle = At<char*>(self, offset + 4);
        auto tex = At<char*>(self, offset);
        if (!handle) return optional && !tex;
        auto s = reinterpret_cast<Surface*>(handle - offsetof(Surface, read));
        if (s->table != 0x1DBEBDC || s->cube || s->extra || !s->level ||
            (tex && (!s->read || tex != reinterpret_cast<char*>(&s->read->flags)))) return false;
        if (surfaces.Find(&s->level)) return true;  // aliases of DefaultColor and LightAttenuation
        D3DSURFACE_DESC d{};
        if (FAILED(s->level->GetDesc(&d)) || d.Width != old.w || d.Height != old.h ||
            d.Pool != D3DPOOL_DEFAULT || !MakeTexture(s->read, old, size) || !MakeTexture(s->write, old, size)) return false;
        auto level = surfaces.Add(&s->level);
        if (!level) return false;
        if (s->write) {
            auto write = textures.Find(&s->write->object);
            return write && SUCCEEDED(write->GetSurfaceLevel(0, level)) && *level;
        }
        Count(size, d);
        // Preserve the readable depth surface supplied by GraphicsEffects.
        if (d.Format == intz) {
            IDirect3DTexture9* depth = nullptr;
            if (FAILED(device->CreateTexture(size.w, size.h, 1, D3DUSAGE_DEPTHSTENCIL, intz,
                                              D3DPOOL_DEFAULT, &depth, nullptr)) || !depth) return false;
            HRESULT hr = depth->GetSurfaceLevel(0, level);
            depth->Release();
            return SUCCEEDED(hr) && *level;
        }
        if (d.Usage & D3DUSAGE_DEPTHSTENCIL)
            return SUCCEEDED(device->CreateDepthStencilSurface(size.w, size.h, d.Format, d.MultiSampleType,
                                                               d.MultiSampleQuality, FALSE, level, nullptr)) && *level;
        return (d.Usage & D3DUSAGE_RENDERTARGET) &&
               SUCCEEDED(device->CreateRenderTarget(size.w, size.h, d.Format, d.MultiSampleType,
                                                     d.MultiSampleQuality, FALSE, level, nullptr)) && *level;
    }

    bool Prepare(void* self, Size old, Size size) {
        // FilterColor, DefaultColor and its alias, scratch, depth, UI
        // ping-pong, light and its alias, velocity, AO and fog. Leave
        // shadow maps, exposure, probes and FullscreenDepth alone.
        if (!Target(self, 0x54, old.Filter(), size.Filter()) ||
            !Target(self, 0x60, old, size) || !Target(self, 0x6C, old, size) ||
            !Target(self, 0x78, old, size, true) || !Target(self, 0x84, old, size) ||
            !Target(self, 0x18C, old, size) || !Target(self, 0xB4, old, size) ||
            !Target(self, 0xFC, old, size) || !Target(self, 0xD8, old, size, true)) return false;
        for (unsigned offset : {0xC0u, 0xCCu, 0xE4u, 0xF0u})
            if (!Target(self, offset, old.Half(), size.Half(), true)) return false;
        return true;
    }
};

} // namespace supersampling
