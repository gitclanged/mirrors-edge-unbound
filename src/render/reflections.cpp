// Planar mirrors only. No per-draw or per-frame hook on the main scene.
#include "../core/script.h"
#include "effects.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace {
using ub::At;
struct Size {
    UINT w, h;
    bool operator==(const Size&) const = default;
};

Size Target(Size asset, Size screen, Size scene, int mode) {
    if (mode != 1 && mode != 2) return asset;
    // All four cooked readers use ScreenPosition.xy (ScreenAlign). Their UV
    // denominator is the scene buffer even for a reduced or letterboxed view.
    // Never enlarge that buffer or generate unused lower mips.
    Size limit{std::min(screen.w, scene.w), std::min(screen.h, scene.h)};
    if (limit.w < asset.w || limit.h < asset.h) return asset;
    if (mode == 2) return limit;
    auto sharp = [](UINT n, UINT full) { return std::min(full, std::max(2 * n, (full + 1) / 2)); };
    return {sharp(asset.w, limit.w), sharp(asset.h, limit.h)};
}

// FD3D9Surface owns references to two texture wrappers, identical on the
// facade and menu, distinct on the monitor. Resolve can swap their roles
// (18B8E40). Keep the wrappers, handles, flags, sampler and swap link intact.
struct Texture {
    uintptr_t table;
    int refs;
    IDirect3DTexture9* texture;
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

bool Compatible(IDirect3DTexture9* tex, const D3DSURFACE_DESC& d) {
    D3DSURFACE_DESC other{};
    return tex && tex->GetLevelCount() == 1 && SUCCEEDED(tex->GetLevelDesc(0, &other)) &&
        d.Width == other.Width && d.Height == other.Height && d.Format == other.Format &&
        other.Pool == D3DPOOL_DEFAULT && other.Usage == D3DUSAGE_RENDERTARGET;
}

bool Replace(IDirect3DDevice9* dev, Surface& s, Size old, Size next) {
    D3DSURFACE_DESC d{};
    if (!s.level || FAILED(s.level->GetDesc(&d)) || d.Width != old.w || d.Height != old.h ||
        d.MultiSampleType != D3DMULTISAMPLE_NONE || (d.Format != D3DFMT_A8R8G8B8 && d.Format != D3DFMT_A16B16G16R16F) ||
        !Compatible(s.write->texture, d) || (s.read != s.write && !Compatible(s.read->texture, d))) return false;
    // Allocate the entire replacement first. Transfer each COM reference
    // exactly once, leaving all old resources valid if any call fails.
    IDirect3DTexture9 *write = nullptr, *read = nullptr;
    IDirect3DSurface9* level = nullptr;
    auto create = [&](IDirect3DTexture9** out) {
        return SUCCEEDED(dev->CreateTexture(next.w, next.h, 1, D3DUSAGE_RENDERTARGET,
                         d.Format, D3DPOOL_DEFAULT, out, nullptr)) && *out;
    };
    bool ok = create(&write) && (s.read == s.write || create(&read)) &&
        SUCCEEDED(write->GetSurfaceLevel(0, &level)) && level;
    if (ok) {
        std::swap(s.level, level);
        std::swap(s.write->texture, write);
        if (read) std::swap(s.read->texture, read);
    }
    if (level) level->Release();
    if (write) write->Release();
    if (read) read->Release();
    return ok;
}

// Render thread only. Never hold a D3D reference across a reset. A failed
// allocation gets another try on a new target size or resource.
struct Capture {
    void* resource;
    Size original, current, attempted;
} captures[4];
std::atomic<int> mode;
std::atomic<bool> refresh;
bool ready;

void Preview(const char* value) {
    mode = std::atoi(value);
    refresh = true;
}

Surface* Binding(void* resource, bool pair) {
    auto handle = At<char*>(resource, 0x34);
    if (!handle) return nullptr;
    auto s = reinterpret_cast<Surface*>(handle - offsetof(Surface, read));
    if (s->table != 0x1DBEBDC || s->cube || s->extra || !s->read || !s->write ||
        s->read->table != 0x1DBF59C || s->write->table != 0x1DBF59C || (s->read != s->write) != pair ||
        s->link != (char*)resource + 0x50 || At<void*>(resource, 0x50) != &s->read->flags) return nullptr;
    return s;
}

void Resize(void* owner, void* resource, IDirect3DDevice9* dev, Size screen, Size scene, int setting) {
    Capture* slot = nullptr;
    for (auto& c : captures) {
        if (c.resource == resource) { slot = &c; break; }
        if (!c.resource && !slot) slot = &c;
    }
    if (!slot || (!setting && !slot->resource)) return;
    auto& size = At<Size>(owner, 0xBC);
    bool pair = (At<unsigned>(owner, 0xB8) & 2) != 0;
    if (!slot->resource) {
        // Reject non-shipping layouts rather than assuming that another
        // material also uses an undistorted screen-space sample.
        if (size != (pair ? Size{512, 256} : Size{1280, 720}) || (At<unsigned>(owner, 0xB8) & 4)) return;
        *slot = {resource, size, size, {}};
    }
    Size want = Target(slot->original, screen, scene, setting);
    if (slot->attempted == want || size != slot->current) return;
    slot->attempted = want;
    if (size == want) return;
    Surface* s = Binding(resource, pair);
    if (!s || !Replace(dev, *s, size, want)) {
        ub::Log("Reflections: incompatible target or allocation failed, keeping %ux%u", size.w, size.h);
        return;
    }
    // Both FRenderTarget and FTextureResource getters read the owner.
    // The original code computes its viewport and resolve after this point.
    ub::Log("Reflections: %ux%u -> %ux%u, %s", size.w, size.h, want.w, want.h,
            pair ? "two textures" : "one texture");
    size = slot->current = want;
}

using ReleaseFn = void(__thiscall*)(void*);
ReleaseFn release;
void Forget(void* resource) {
    if ((char*)resource + 0x30 == ub::facadeTarget) ub::facadeTarget = nullptr;
    for (auto& c : captures) if (c.resource == resource) {
        auto owner = At<void*>(resource, 0x4C);
        if (owner && At<Size>(owner, 0xBC) == c.current) At<Size>(owner, 0xBC) = c.original;
        c = {};
        break;
    }
}
void __fastcall Release(void* resource, void*) {
    Forget(resource);
    release(resource);
}

void Update(void* owner, void* resource) {
    if (!resource || At<uintptr_t>(resource, 0) != 0x1C892DC ||
        At<void*>(resource, 0x4C) != owner || At<uintptr_t>(owner, 0) != 0x1C89188) return;
    auto rhi = ub::Global<void*>(0x1FF8AF0);
    auto back = rhi ? At<void*>(rhi, 0x14) : nullptr;
    auto surface = back ? At<IDirect3DSurface9*>(back, 8) : nullptr;
    D3DSURFACE_DESC d{};
    if (surface && SUCCEEDED(surface->GetDesc(&d)) && At<void*>(rhi, 0x10)) {
        Resize(owner, resource, At<IDirect3DDevice9*>(rhi, 0x10), {d.Width, d.Height},
               ub::Global<Size>(0x1FFCC1C), mode.load(std::memory_order_relaxed));
    }
}

// A cold D3D allocation can take milliseconds. Do it during resource
// initialization when possible, before the deferred clear, so walking
// into view does not normally have to allocate. Ignore the 16x16 probes.
void __fastcall BeforeClear(void* deferred, void*, int once) {
    auto resource = (char*)deferred - 0x38;
    auto owner = At<void*>(resource, 0x4C);
    if (owner && At<UINT>(owner, 0xBC) >= 512) {
        char path[160];
        ub::ObjectPath(owner, path, sizeof path);
        bool facade = !_stricmp(path, "M_SP01.T_EdgeReflection_01_R");
        if (facade || !_stricmp(path, "UI_City.T_CityReflection_01_R") ||
            !_stricmp(path, "M_Reflections.SP06.T_TrainingFacilityMonitorReflection_01_R")) {
            if (facade) ub::facadeTarget = resource + 0x30;
            if (mode.load(std::memory_order_relaxed)) Update(owner, resource);
            // A device reset clears even an original-size mirror. If the
            // game is paused it won't otherwise redraw until the next tick.
            refresh = true;
        }
    }
    ((void(__thiscall*)(void*, int))0xF3EC40)(deferred, once);
}

// The pause screen keeps drawing the scene with the world clock stopped.
// On a live edit or Cancel request one stock one-shot capture, preserving
// the distance, frustum and plane checks. Only one live mirror per map.
int __fastcall Due(void* probe, void*, void* family) {
    auto stock = (int(__thiscall*)(void*, void*))0xF96860;
    auto& interval = At<float>(probe, 0x30);
    if (interval != 0.001f) return stock(probe, family);
    if (refresh.load(std::memory_order_acquire) && refresh.exchange(false)) {
        auto& last = At<float>(probe, 0x28);
        float previous = last;
        interval = last = 0;
        int result = stock(probe, family);
        last = previous;
        interval = 0.001f;
        return result;
    }
    // The stock 1 ms threshold can round up to two frames near 1 kHz.
    // A small positive interval still requires the world clock to advance.
    int setting = mode.load(std::memory_order_relaxed);
    if (setting != 1 && setting != 2) return stock(probe, family);
    interval = 1.e-30f;
    int result = stock(probe, family);
    interval = 0.001f;
    return result;
}

void __fastcall Mirror(void* matrix, void*, void* plane) {
    // Recheck for a new resolution, a live edit or an early load with no
    // backbuffer. Only after all stock gates. FSceneCaptureProbeReflect
    // +40 is the plane. The target was just validated at F9BCC7.
    auto probe = (char*)plane - 0x40;
    if (!ub::extraMirrorTarget && At<uintptr_t>(probe, 0) == 0x1CA2D68) {
        auto owner = At<void*>(probe, 0x10);
        if (owner) Update(owner, At<void*>(owner, 0xB4));
    }
    ((void(__thiscall*)(void*, void*))0xF960B0)(matrix, plane);
}

void __fastcall DrawMirror(void* renderer, void*) {
    // Keep stock and failed allocations on their original path. Avoid a
    // second SMAA pass and reallocating its scratch buffers twice a frame
    // when the mirror has a different size or format than the main view.
    auto previous = ub::enlargedMirrorRenderer;
    auto target = At<void*>(renderer, 0x10);
    if (target && target == ub::extraMirrorTarget) {
        // Keep the side window in linear scene light for the glass material.
        At<int>(renderer, 0x3C) = 0;
        ub::extraMirrorWidth = At<UINT>(renderer, 0xA0);
        ub::extraMirrorHeight = At<UINT>(renderer, 0xA4);
        ub::enlargedMirrorRenderer = renderer;
    } else for (const auto& c : captures) if (c.resource && c.current != c.original &&
            target == (char*)c.resource + 0x30) {
        ub::enlargedMirrorRenderer = renderer;
        // Only UI_City has the 10,000-unit far limit. Mark this picture
        // before visibility is tested, including the following main view.
        auto view = At<void*>(renderer, 0x44);
        if (view && At<float>(view, 0x244) == 10000.f * 10000.f)
            ub::Shared().cityMirrorFrame = ub::Shared().presents;
        break;
    }
    ((void(__thiscall*)(void*))0xCE6C80)(renderer);
    ub::enlargedMirrorRenderer = previous;
}

bool Early() {
    return ub::HookFn(0xE7F210, (void*)Release, (void**)&release, "\x56\x8B\xF1\x8B\x06", 5, "reflection release") &&
        ub::PatchCall(0xF9C2C3, 0xCE6C80, (void*)DrawMirror, "planar reflection draw") &&
        ub::PatchCall(0xF9BEEA, 0xF960B0, (void*)Mirror, "visible planar reflection") &&
        ub::PatchCall(0xE7F125, 0xF3EC40, (void*)BeforeClear, "planar reflection initial size") &&
        ub::PatchCall(0xF9BCE9, 0xF96860, (void*)Due, "planar reflection cadence");
}
void Ready() {
    mode = ub::CfgInt("Graphics", "Reflections", 1);
    ready = true;
    ub::RegisterMenuSetting("Graphics", "Reflections", Preview);
}
} // namespace
UB_MODULE(reflections, "Reflections", Early, Ready, nullptr, nullptr);

int ub::MirrorDetail() { return ready ? mode.load(std::memory_order_relaxed) : -1; }
