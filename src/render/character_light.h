#pragma once
#include "../core/core.h"
#include <d3d9.h>

namespace ub::character {

// All pointers in these records are borrowed for one render-thread call.
enum class Surface : uint8_t { Unknown, Uniform, Glove, Skin, Mixed };
struct Texture {
    Surface surface;
    uint8_t compression, group;
    bool occlusion;
    char path[128];
};
struct Shader {
    uint32_t hash;
    bool bones, sh, supported;
    char sampler[16][32];                  // only populated for the capture harness
};
struct Section {
    uintptr_t pass;
    unsigned dpg, first, triangles;
    const void* material;
};
constexpr uintptr_t LightPass = 0x01CB8784;
struct Draw {
    D3DPRIMITIVETYPE type;
    INT base;
    UINT min, vertices, first, count;
    HRESULT Issue(IDirect3DDevice9* d) const {
        return d->DrawIndexedPrimitive(type, base, min, vertices, first, count);
    }
};
struct States {
    DWORD blend, src, dst, op, z, write, func, mask, test, stencil, fog;
    DWORD stencilFunc, fail, zfail, pass, twoSided;
    bool Read(IDirect3DDevice9* d);
    bool Eligible() const;
};

void TextureCreated(void* texture, const void* owner, const char* path, unsigned format);
void TextureDestroyed(void* texture);
const Texture* FindTexture(void* texture);

// Test-only snapshots, filled in place during a single picture, written on the game thread.

bool Recording();
void Record(IDirect3DDevice9* d, const Section& section, const Draw& draw, const Shader* vs,
            const Shader* ps, const char* reason, const char* result, Surface surface);
} // namespace ub::character
