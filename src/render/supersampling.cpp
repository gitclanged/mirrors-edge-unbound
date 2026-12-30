// Supersample the world, including post-processing, then resolve into the
// normal viewport. SceneScale owns view selection and the KeepFps controller.
#include "../core/core.h"
#include "supersampling.h"
#include "scene_targets.h"
#include "smoothing.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <d3d9.h>
#ifndef SUPERSAMPLING_TEST
#include "shaders/supersampling.h"
#else
static const DWORD g_sh_supersampling[] = {0};
#endif

namespace supersampling {
int requested;
IDirect3DPixelShader9* shader;
Size native, enlarged;

int Choice(int value) {
    return value >= 125 && value <= 200 && value % 25 == 0 ? value : 100;
}

template<class Try> int Select(int top, Size output, Size limits, Try attempt) {
    for (int step = top; step > 100; step -= 25) {
        Size s = output.Scaled(step);
        if (s.w <= limits.w && s.h <= limits.h && attempt(s)) return step;
    }
    return 100;
}

bool Headroom() {
    MEMORYSTATUSEX info{sizeof info};
    return GlobalMemoryStatusEx(&info) && info.ullAvailVirtual >= (1ull << 30);
}

using ResourceFn = void(__thiscall*)(void*);
void ReleaseShader() {
    if (shader) { shader->Release(); shader = nullptr; }
}
void __fastcall Init(void* self, void*) {
    ((ResourceFn)0xCEA880)(self);
    if (!enabled || uintptr_t(self) != targets) return;
    ReleaseShader(); // Init can repeat without a matching Release.
    percent.store(100);
    Size old = At<Size>(self, 0x24);
    if (!old.w || !old.h) return;
    auto device = Global<IDirect3DDevice9*>(0x2079CCC);
    D3DCAPS9 caps{};
    D3DSURFACE_DESC back{};
    IDirect3DSurface9* buffer = nullptr;
    if (device && SUCCEEDED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &buffer)) && buffer) {
        buffer->GetDesc(&back);
        buffer->Release();
    }
    Size screen{back.Width, back.Height};
    // Skip the smaller startup movie. A letterboxed or pillarboxed scene
    // fills one axis only and may never request a second allocation.
    if (old.w < screen.w && old.h < screen.h) return;
    int selected = 100;
    unsigned failed = 0;
    uint64_t bytes = 0;
    if (screen.w >= 100 && screen.h >= 100 && screen.w <= 16384 && screen.h <= 16384 &&
        Headroom() && SUCCEEDED(device->GetDeviceCaps(&caps)) &&
        SUCCEEDED(device->CreatePixelShader((const DWORD*)g_sh_supersampling, &shader)) && shader) {
        selected = Select(requested, screen, {caps.MaxTextureWidth, caps.MaxTextureHeight}, [&](Size size) {
            size.w = std::max(size.w, old.w);
            size.h = std::max(size.h, old.h);
            Replacement pending{device};
            if (!pending.Prepare(self, old, size)) { failed = pending.current; return false; }
            if (!Headroom()) return false;
            pending.textures.Commit();
            pending.surfaces.Commit();
            native = old;
            enlarged = size;
            Dimensions(self, size);
            bytes = pending.bytes;
            return true;
        });
    }
    if (selected == 100) ReleaseShader();
    percent.store(selected);
    Size set = At<Size>(self, 0x24);
    char reason[80]{};
    if (failed) sprintf_s(reason, " - target +%X unavailable", failed);
    else if (selected < requested) strcpy_s(reason, " - device or memory limit");
    ub::Log("Supersampling: requested %d%%, using %d%% at %ux%u, buffers %ux%u (%.1f MiB replaced)%s",
            requested, selected, screen.w, screen.h, set.w, set.h, bytes / 1048576., reason);
}

void __fastcall Release(void* self, void*) {
    if (enabled && uintptr_t(self) == targets) {
        percent.store(100);
        ReleaseShader();
        // Allocate can already have increased one axis before the release.
        // Keep that request, never hand an oversized old axis to stock Init.
        if (enlarged.w) {
            Size s = At<Size>(self, 0x24);
            if (s.w == enlarged.w) s.w = native.w;
            if (s.h == enlarged.h) s.h = native.h;
            Dimensions(self, s);
            enlarged = {};
        }
    }
    ((ResourceFn)0xCEA330)(self);  // includes GraphicsEffects' release detour
}

// Same twelve stack words as the 10C5B30 fullscreen quad. The engine has
// already bound the tone-mapped scene and the normal destination viewport.
struct Quad {
    float x, y, w, h, u, v, sw, sh;
    UINT screenW, screenH, texW, texH;
};
static_assert(sizeof(Quad) == 48);
void __cdecl Resolve(Quad q) {
    auto draw = (void(__cdecl*)(Quad))0x10C5B30;
    if (!resolving || !shader || q.u || q.v || !(q.w > 0 && q.h > 0 && q.sw >= q.w && q.sh >= q.h &&
        (q.sw > q.w || q.sh > q.h) && q.sw <= 2*q.w && q.sh <= 2*q.h && q.sw <= q.texW && q.sh <= q.texH)) return draw(q);
    auto d = Global<IDirect3DDevice9*>(0x2079CCC);
    IDirect3DPixelShader9* prev = nullptr;
    float saved[8];
    if (!d || FAILED(d->GetPixelShaderConstantF(0, saved, 2)) || FAILED(d->GetPixelShader(&prev))) return draw(q);
    float params[] = {q.sw / q.w, q.sh / q.h, 1.f / q.texW, 1.f / q.texH, q.x, q.y, q.sw - 1, q.sh - 1};
    if (SUCCEEDED(d->SetPixelShader(shader))) {
        d->SetPixelShaderConstantF(0, params, 2);
        draw(q);
        d->SetPixelShaderConstantF(0, saved, 2);
        d->SetPixelShader(prev);
        static bool reported;
        if (!reported) {
            ub::Log("Supersampling: linear resolve %.0fx%.0f -> %.0fx%.0f", q.sw, q.sh, q.w, q.h);
            reported = true;
        }
    } else draw(q);
    if (prev) prev->Release();
}

constexpr char callbacks[] = "\x80\xA8\xCE\x00\x30\xA3\xCE\x00";
bool Compatible() {
    // The base constructor also has both callbacks. Check which table the
    // concrete scene resource installs immediately before registration.
    return !memcmp((void*)0xCEA5E5, "\xC7\x06\x60\x4F\xC5\x01", 6) &&
           !memcmp((void*)0x1C54F64, callbacks, 8) &&
           !memcmp((void*)0xCEA880, "\x6A\xFF\x68\xC8\xC5\x98\x01", 7) &&
           !memcmp((void*)0xCEA330, "\x6A\xFF\x68\xE0\xC2\x98\x01", 7) &&
           !memcmp((void*)0x10666B9, "\xE8\x72\xF4\x05\x00", 5) &&
           !memcmp((void*)0xCE7EF7, "\x89\x86\x30\x02\x00\x00", 6);
}
bool Install() {
    if (!Compatible()) { ub::Log("SKIP Supersampling: unexpected scene or resolve bytes"); return false; }
    const void* methods[] = {(void*)Init, (void*)Release};
    return ub::PatchBytes(0x1C54F64, methods, callbacks, 8, "Supersampling scene targets") &&
           ub::PatchCall(0x10666B9, 0x10C5B30, (void*)Resolve, "Supersampling linear resolve");
}
bool Early() {
    if (ub::fsrActive) return true;
    requested = Choice(ub::CfgInt("Graphics", "Supersampling", 100));
    if (requested > 100) install = Install;
    return true;
}
} // namespace supersampling
UB_MODULE(supersampling, "Supersampling", supersampling::Early, nullptr, nullptr, nullptr);
