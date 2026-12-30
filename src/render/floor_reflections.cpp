// Opaque, directionally lightmapped floors. See docs/dev/FLOORS.md for the package survey.
// Keep only the visible batches of the current view. Replay their original positions
// against the live depth buffer, leaving coverage, alpha and all later draws alone.
#include "../core/script.h"
#include "effects.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#ifndef UB_FLOOR_TEST
#include "shaders/floor_trace.h"
#include "shaders/floor_apply.h"
#include "shaders/floor_filter.h"
#endif

namespace {
using ub::At;

constexpr uintptr_t ModelComponent = 0x01C92730;

// Use whole object paths. Cube maps on pillars, grates and windows are not evidence
// of a polished floor, even when the material inherits the same base shader.
// These are per-material response limits, not constants read back from D3D.
// For the known normal-mapped shaders, s3 is the tangent normal. A negative
// scale selects the mall's second UV set packed in TEXCOORD1.wz.
struct TileUV { float x, y; };
struct Floor { float weight, contrast; TileUV uv; uintptr_t component; };

Floor Lookup(const char* path) {
    static constexpr struct { const char* path; Floor floor; } materials[] = {
        {"P_SP01.BSPMaterials.M_SP01_FloorTexture_01", {.60f, .36f, {2, 2}}},
        {"P_SP01.BSPMaterials.M_SP01_FloorTexture_02", {.60f, .36f, {2, 2}}},
        {"i_Office.BSPMaterials.MI_OfficeFloor_02", {.39f, .23f}},
        {"i_Office.BSPMaterials.M_OfficeFloor_03", {.455f, .23f}},
        {"i_Mall.BSPMaterials.M_MallFloor_01", {.585f, .23f, {-1, 1}}},
        {"i_Mall.BSPMaterials.M_MallFloor_02", {.585f, .23f, {-1, 1}}},
        {"i_Mall.BSPMaterials.MI_MallFloor_06", {.52f, .23f}},
        {"i_Mall.BSPMaterials.MI_MallFloor_09", {.52f, .23f}},
        {"i_Mall.BSPMaterials.MI_MallFloor_10", {.52f, .23f}},
        {"P_SP09.BSPMaterials.M_LobbyFloor_01", {.585f, .063f, {1, 1}, ModelComponent}},
        {"P_SP09.BSPMaterials.M_LobbyFloor_03", {.585f, .063f, {1, 1}, ModelComponent}},
        {"P_SP09.BSPMaterials.M_LobbyFloor_04", {.585f, .063f, {.06f, .06f}, ModelComponent}},
        {"P_SP09.BSPMaterials.M_LobbyFloor_04b", {.585f, .063f, {.5f, .25f}, ModelComponent}},
        {"P_SP09.BSPMaterials.M_LobbyFloor_04c", {.585f, .063f, {.5f, .25f}, ModelComponent}},
        {"P_SP09.InstanceMats.M_LobbyFloor_02_Black", {.585f, .063f, {}, ModelComponent}},
        {"P_SP09.InstanceMats.M_LobbyFloor_02_White", {.585f, .063f, {}, ModelComponent}},
    };
    for (const auto& m : materials) if (!_stricmp(path, m.path)) return m.floor;
    return {};
}

// E57CE0, E58250 and E7E5F0 construct these two rendering proxies. Require the
// reverse link to the unselected proxy. No call through an unknown game's vtable.
const void* Material(const void* proxy) {
    if (!proxy) return nullptr;
    const auto type = At<uintptr_t>(proxy, 0);
    const bool instance = type == 0x01C7FE58;
    if (!instance && type != 0x01C88F54) return nullptr;
    auto owner = At<void*>(proxy, instance ? 8 : 4);
    if (!owner || At<uintptr_t>(owner, 0) != (instance ? 0x01C7FE70u : 0x01AF1370u) ||
        At<void*>(owner, instance ? 0x78 : 0x238) != proxy) return nullptr;
    return owner;
}

// Cache by all three FNames, including their numbers. Render proxies, meshes and
// the owners themselves may all be destroyed and their addresses reused on travel.
Floor Classify(const void* owner) {
    auto group = At<void*>(owner, 0x28);
    auto package = group ? At<void*>(group, 0x28) : nullptr;
    if (!package || At<void*>(package, 0x28)) return {};
    struct Entry { uint64_t name, group, package; Floor floor; };
    static Entry names[4096];
    const auto key = [](const void* o) {
        uint64_t name;
        memcpy(&name, static_cast<const char*>(o) + 0x2C, sizeof name);
        return name;
    };
    const uint64_t id = key(owner);
    Entry& e = names[(unsigned(id) ^ unsigned(id >> 32) * 97u) & 4095];
    if (e.name != id || e.group != key(group) || e.package != key(package)) {
        char path[160];
        ub::ObjectPath(owner, path, sizeof path);
        e = {id, key(group), key(package), Lookup(path)};
    }
    return e.floor;
}

constexpr UINT Streams = 4, Registers = 16, Capacity = 256;
constexpr float Range = 1780.f, Lateral = 760.f, DropLimit = 440.f;

// Every point in view satisfies |view.x| <= view.z * (1 + |P20|) / P00.
// Intersect that cone with the trace sphere to bound displacement along the
// camera's right axis. A perpendicular component can contribute at most the
// sphere radius times the length of the remaining two matrix elements.
struct Reach {
    float x = Range, y = Range;
    Reach() = default;
    explicit Reach(const void* view) {
        const auto& proj = At<float[16]>(view, 0x90);
        const auto& m = At<float[16]>(view, 0x50);
        if (!(proj[0] > 0 && At<float>(view, 0x1DC) > 0)) return;
        float width = 1 + std::abs(proj[8]);
        float lateral = Range * width / std::sqrt(width * width + proj[0] * proj[0]);
        if (lateral > Lateral) lateral = Lateral;
        // Extra room for the reconstruction footprint at a screen edge.
        x = lateral + Range * std::sqrt(m[1]*m[1] + m[2]*m[2]) + 24;
        y = lateral + Range * std::sqrt(m[5]*m[5] + m[6]*m[6]) + 24;
    }
};

// 101DC50 attaches the primitive to FStaticMesh. BBFBB0 copies its world-space
// centre, extents and radius from +2C. Reject whole sections only outside the
// same smooth falloff used by the shader, before asking D3D for any state.
bool InRange(const void* mesh, const void* view, uintptr_t componentType, const Reach& reach) {
    const auto primitive = At<void*>(mesh, 0xD8);
    if (!primitive) return false;
    // Require BSP in the lobby, where props reuse these materials. Elsewhere
    // even an object in the BSPMaterials group can be on a static mesh.
    if (componentType) {
        const auto component = At<void*>(primitive, 0x0C);
        if (!component || At<uintptr_t>(component, 0) != componentType) return false;
    }
    const auto& center = At<float[3]>(primitive, 0x2C);
    const auto& extent = At<float[3]>(primitive, 0x38);
    const auto& eye = At<float[3]>(view, 0x1D0);
    float height = eye[2] - center[2];
    if (height + extent[2] <= 0 || height - extent[2] >= DropLimit) return false;
    if (std::abs(eye[0] - center[0]) > extent[0] + reach.x ||
        std::abs(eye[1] - center[1]) > extent[1] + reach.y) return false;
    float distance2 = 0;
    for (int j = 0; j < 3; ++j) {
        float nearEdge = std::abs(eye[j] - center[j]) - extent[j];
        if (nearEdge > 0) distance2 += nearEdge * nearEdge;
    }
    return distance2 < Range * Range;
}

template<class T> void Drop(T*& p) { if (p) p->Release(); p = nullptr; }
struct Stream {
    IDirect3DVertexBuffer9* vb;
    UINT offset, stride;
    bool Read(IDirect3DDevice9* d, UINT i) { return SUCCEEDED(d->GetStreamSource(i, &vb, &offset, &stride)); }
    bool Bind(IDirect3DDevice9* d, UINT i) const { return SUCCEEDED(d->SetStreamSource(i, vb, offset, stride)); }
};
// CDFAD0 sets the factory streams (B34240) and bound shader state once for
// the group. CDDFD0 can still change constants and culling per mesh.
struct Input {
    Stream streams[Streams];
    IDirect3DBaseTexture9* normal;
    TileUV uv;
    IDirect3DVertexShader9* shader;
    IDirect3DVertexDeclaration9* decl;
    void Release() {
        for (auto& s : streams) Drop(s.vb);
        Drop(normal);
        Drop(shader);
        Drop(decl);
    }
    bool Read(IDirect3DDevice9* d, TileUV scale = {}) {
        uv = {};
        if (scale.x && SUCCEEDED(d->GetTexture(3, &normal)) && normal) {
            if (normal->GetType() == D3DRTYPE_TEXTURE) uv = scale;
            else Drop(normal);
        }
        if (FAILED(d->GetVertexShader(&shader)) || !shader ||
            FAILED(d->GetVertexDeclaration(&decl)) || !decl) return false;
        D3DVERTEXELEMENT9 elements[MAXD3DDECLLENGTH + 1];
        UINT n = MAXD3DDECLLENGTH + 1;
        if (FAILED(decl->GetDeclaration(elements, &n)) || n < 2 || n > MAXD3DDECLLENGTH + 1 ||
            elements[n - 1].Stream != 0xff) return false;
        for (UINT i = 0; i + 1 < n; ++i) {
            const UINT s = elements[i].Stream;
            if (s >= Streams || (!streams[s].vb && (!streams[s].Read(d, s) || !streams[s].vb))) return false;
        }
        return true;
    }
    bool Bind(IDirect3DDevice9* d) const {
        for (UINT i = 0; i < Streams; ++i)
            if (streams[i].vb && !streams[i].Bind(d, i)) return false;
        return SUCCEEDED(d->SetVertexDeclaration(decl)) && SUCCEEDED(d->SetVertexShader(shader)) &&
               SUCCEEDED(d->SetTexture(2, normal));
    }
};
struct Geometry {
    IDirect3DIndexBuffer9* indices;
    float vs[4 * Registers];
    // Depth equality needs the rasterization bias of the original draw.
    // The last draw before fog can leave a different bias on the device.
    DWORD depthBias, slopeBias;
    bool Read(IDirect3DDevice9* d) {
        return SUCCEEDED(d->GetIndices(&indices)) && SUCCEEDED(d->GetVertexShaderConstantF(0, vs, Registers)) &&
               SUCCEEDED(d->GetRenderState(D3DRS_DEPTHBIAS, &depthBias)) &&
               SUCCEEDED(d->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, &slopeBias));
    }
    bool Bind(IDirect3DDevice9* d, const Geometry* prev) const {
        bool ok = true;
        if (!prev || indices != prev->indices) ok &= SUCCEEDED(d->SetIndices(indices));
        if (!prev || memcmp(vs, prev->vs, sizeof vs)) ok &= SUCCEEDED(d->SetVertexShaderConstantF(0, vs, Registers));
        if (!prev || depthBias != prev->depthBias) ok &= SUCCEEDED(d->SetRenderState(D3DRS_DEPTHBIAS, depthBias));
        if (!prev || slopeBias != prev->slopeBias) ok &= SUCCEEDED(d->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, slopeBias));
        return ok;
    }
};
struct Draw : Geometry {
    Input own;
    const Input* input;
    DWORD cull;
    UINT first, count, min, vertices;
    float weight, contrast;
    void Release() {
        Drop(indices);
        if (input == &own) own.Release();
        input = nullptr;
    }
    bool Save(IDirect3DDevice9* d, const void* mesh, const Floor& floor, const Input* shared = nullptr) {
        first = At<UINT>(mesh, 0xB0);
        count = At<UINT>(mesh, 0xB4);
        min = At<UINT>(mesh, 0xB8);
        const UINT last = At<UINT>(mesh, 0xBC);
        vertices = last - min + 1;
        weight = floor.weight;
        contrast = floor.contrast;
        if (!count || count > (UINT_MAX - first) / 3 || last < min || !vertices ||
            vertices > 65536 || !Read(d) || !indices ||
            FAILED(d->GetRenderState(D3DRS_CULLMODE, &cull))) return false;
        input = shared ? shared : &own;
        return shared || own.Read(d, floor.uv);
    }
    bool Apply(IDirect3DDevice9* d, const Draw* prev = nullptr) const {
        const float params[4] = {weight, input->uv.x, input->uv.y, contrast};
        return ((prev && input == prev->input) || input->Bind(d)) && Bind(d, prev) &&
               ((prev && cull == prev->cull) || SUCCEEDED(d->SetRenderState(D3DRS_CULLMODE, cull))) &&
               ((prev && input == prev->input && weight == prev->weight && contrast == prev->contrast) || SUCCEEDED(d->SetPixelShaderConstantF(5, params, 1))) &&
               SUCCEEDED(d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, min, vertices, first, count));
    }
};

std::atomic<bool> enabled;
bool installed;
bool supersampling;
struct Frame {
    Draw draws[Capacity];
    Reach reach;
    UINT n;
    const Input* shared;
    const void* view;
    bool resolved, overflow;
    IDirect3DDevice9* device;
    void Clear() {
        while (n) draws[--n].Release();
        shared = nullptr;
        view = nullptr;
        device = nullptr;
        overflow = false;
    }
} frame;

#ifndef UB_FLOOR_TEST
const void* collecting;
Floor current;
using Batch = void(__fastcall*)(void*, void*, const void*, const void*, const void*, int*);
Batch original;

void __fastcall FloorBatch(void* list, void* edx, const void* view, const void* item, const void* group, int* bound) {
    if (view != collecting || !view) return original(list, edx, view, item, group, bound);
    const auto mesh = At<void*>(item, 4);
    const auto proxy = At<void*>(group, 0x0C);
    if (!*bound) {
        frame.shared = nullptr;
        const auto owner = Material(proxy);
        current = owner ? Classify(owner) : Floor{};
    }
    original(list, edx, view, item, group, bound);
    if (!current.weight || At<void*>(mesh, 0x18) != proxy ||
        ((At<unsigned>(mesh, 0xCC) >> 9) & 7) != 1 ||
        !InRange(mesh, view, current.component, frame.reach)) return;
    if (frame.n == Capacity) {
        frame.overflow = true;
        ub::EffectNote("floors: too many batches, skipping this view");
        return;
    }
    Draw& draw = frame.draws[frame.n];
    if (draw.Save(frame.device, mesh, current, frame.shared)) {
        frame.shared = draw.input;
        ++frame.n;
    } else { ub::EffectNote("floors: geometry rejected"); draw.Release(); }
}

// The two world base calls use alternate branches for the static lists. Bracket
// both, but stop collecting before any other depth group or scene capture.
void Before(void* renderer, unsigned opaque) {
    if (renderer == ub::enlargedMirrorRenderer) return;
    frame.Clear();
    if (installed && enabled.load(std::memory_order_relaxed) && At<int>(renderer, 0x48) == 1 &&
        (At<unsigned>(renderer, 0x18) & 0x801000) == 0x1000) {
        auto rhi = ub::Global<void*>(0x01FF8AF0);
        frame.device = rhi ? At<IDirect3DDevice9*>(rhi, 0x10) : nullptr;
        frame.resolved = opaque && !ub::Global<int>(0x01FFD9EC);
        if (frame.device) collecting = frame.view = At<void*>(renderer, 0x44);
        if (collecting) frame.reach = Reach(collecting);
    }
}
void After(void*, unsigned) { collecting = nullptr; }
ub::RenderTarget scene, half, filtered;
IDirect3DPixelShader9 *tracePS, *filterPS, *applyPS;
IDirect3DDevice9 *traceDev, *filterDev, *applyDev;
void Reset() {
    frame.Clear();
    scene.Release();
    half.Release();
    filtered.Release();
    Drop(filterPS);
    Drop(tracePS);
    Drop(applyPS);
    traceDev = filterDev = applyDev = nullptr;
}
bool Want() { return frame.n && enabled.load(std::memory_order_relaxed); }

bool Render(const ub::ViewContext& v) {
    struct Finish { ~Finish() { frame.Clear(); } } finish;
    auto d = v.dev;
    if (!frame.n || frame.overflow || frame.device != d || frame.view != v.view ||
        !v.view || ub::enlargedMirrorRenderer) return false;
    const float* matrix = (const float*)((const char*)v.view + 0x50);
    const float lengthSq = matrix[8]*matrix[8] + matrix[9]*matrix[9] + matrix[10]*matrix[10];
    if (!(std::abs(lengthSq - 1.f) < .002f && matrix[9] > .25f && v.proj00 > 0 && v.proj11 > 0)) return false;

    // The filter spans 16 output pixels. Trace and filter at the same
    // density as native even when the geometry has extra samples. Either
    // axis can have bars, so use the axis which fills the display.
    int width = v.rtW, height = v.rtH;
    if (supersampling) {
        int sw = ub::Global<int>(0x1FFA898), sh = ub::Global<int>(0x1FFA89C);
        if (sw >= 100 && sh >= 100 && (width > sw || height > sh)) {
            float scale = std::max(float(width) / sw, float(height) / sh);
            width = int(std::round(width / scale));
            height = int(std::round(height / scale));
        }
    }
    const UINT w = (width + 1) / 2, h = (height + 1) / 2;
    const UINT fw = (w + 1) / 2, fh = (h + 1) / 2;
    if (!ub::EnsurePixelShader(d, filterDev, filterPS, (const DWORD*)g_sh_floor_filter) ||
        !ub::EnsurePixelShader(d, traceDev, tracePS, (const DWORD*)g_sh_floor_trace) ||
        !ub::EnsurePixelShader(d, applyDev, applyPS, (const DWORD*)g_sh_floor_apply) ||
        !filtered.Ensure(d, fw, fh, D3DFMT_A16B16G16R16F) ||
        !half.Ensure(d, w, h, D3DFMT_A16B16G16R16F) ||
        (!frame.resolved && !scene.Ensure(d, v.bufW, v.bufH, D3DFMT_A16B16G16R16F))) {
        ub::EffectNote("floors: missing shader or target");
        return false;
    }

    // CE9090 resolves the ordinary PC base pass before lighting. In the split
    // path that copy can be stale, so resolve the live surface explicitly.
    if (!frame.resolved && FAILED(d->StretchRect(v.sceneColorSurf, nullptr, scene.surf, nullptr, D3DTEXF_NONE))) {
        ub::EffectNote("floors: scene resolve failed");
        return false;
    }
    ub::DeviceStateGuard guard;
    guard.Begin(d, 3, 0, 6);  // Geometry also saves the fullscreen triangle's VS constants.
    if (!guard.ds || guard.rt0 != v.sceneColorSurf) {
        ub::EffectNote("floors: scene not bound");
        return false;
    }
    struct Restore : Geometry {
        IDirect3DDevice9* d;
        DWORD op;
        Stream streams[Streams];
        bool saved;
        ~Restore() {
            if (saved) {
                Bind(d, nullptr);
                for (UINT i = 1; i < Streams; ++i) streams[i].Bind(d, i);
                d->SetRenderState(D3DRS_BLENDOP, op);
            }
            Drop(indices);
            for (auto& s : streams) Drop(s.vb);
        }
    } restore{};
    restore.d = d;
    if (!restore.Read(d) || FAILED(d->GetRenderState(D3DRS_BLENDOP, &restore.op))) return false;
    for (UINT i = 1; i < Streams; ++i) if (!restore.streams[i].Read(d, i)) return false;
    restore.saved = true;

    const float iw = 1.f / v.bufW, ih = 1.f / v.bufH;
    float constants[] = {
        iw, ih, 1.f / width, 1.f / height,
        v.rtW * iw, v.rtH * ih, v.rtX * iw, v.rtY * ih,
        .5f * v.proj00, -.5f * v.proj11, .5f + .5f*v.proj20, .5f - .5f*v.proj21,
        matrix[8], matrix[9], matrix[10], Range,
        float(v.rtX), float(v.rtY), DropLimit, Lateral
    };
    if (width != v.rtW || height != v.rtH) {
        constants[0] *= float(v.rtW) / width;
        constants[1] *= float(v.rtH) / height;
    }
    D3DVIEWPORT9 reduced{0, 0, w, h, 0, 1};
    D3DVIEWPORT9 quarter{0, 0, fw, fh, 0, 1};
    D3DVIEWPORT9 full{DWORD(v.rtX), DWORD(v.rtY), DWORD(v.rtW), DWORD(v.rtH), 0, 1};
    ub::SetSampler(d, 0, frame.resolved ? v.sceneColorTex : scene.tex, true);
    if (FAILED(d->SetPixelShaderConstantF(0, constants, 5)) ||
        FAILED(d->SetRenderTarget(0, half.surf)) || FAILED(d->SetViewport(&reduced)) ||
        !ub::DrawFullscreen(d, w, h, 0, 0, 1, 1, tracePS) ||
        FAILED(d->SetRenderTarget(0, filtered.surf)) || FAILED(d->SetViewport(&quarter))) return false;
    ub::SetSampler(d, 1, half.tex, true);
    if (!ub::DrawFullscreen(d, fw, fh, 0, 0, 1, 1, filterPS) ||
        FAILED(d->SetRenderTarget(0, v.sceneColorSurf)) || FAILED(d->SetViewport(&full)) ||
        FAILED(d->SetDepthStencilSurface(guard.ds)) || FAILED(d->SetRenderState(D3DRS_ZENABLE, TRUE)) ||
        FAILED(d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE)) ||
        FAILED(d->SetRenderState(D3DRS_ZFUNC, D3DCMP_EQUAL)) ||
        FAILED(d->SetRenderState(D3DRS_COLORWRITEENABLE, 7)) ||
        FAILED(d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE)) ||
        FAILED(d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD)) ||
        FAILED(d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA)) ||
        FAILED(d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA)) ||
        FAILED(d->SetPixelShader(applyPS))) return false;
    // Apply replays the original triangles. VPOS counts real scene pixels,
    // while the normal perturbation and blur still use display pixels.
    if (width != int(v.bufW) || height != int(v.bufH) || width != v.rtW || height != v.rtH) {
        const float extent[] = {1.f / v.rtW, 1.f / v.rtH, 1.f / width, 1.f / height};
        if (FAILED(d->SetPixelShaderConstantF(0, extent, 1))) return false;
    }
    ub::SetSampler(d, 1, filtered.tex, true);
    ub::SetSampler(d, 2, nullptr, true);
    d->SetSamplerState(2, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
    d->SetSamplerState(2, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    d->SetSamplerState(2, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
    bool changed = false;
    const Draw* prev = nullptr;
    for (UINT i = 0; i < frame.n; ++i) {
        prev = frame.draws[i].Apply(d, prev) ? &frame.draws[i] : nullptr;
        changed |= prev != nullptr;
    }
    ub::EffectNote("floors: %d batches, MSAA %d, drawn %d", frame.n, v.isMSAA, changed);
    return changed;
}

bool Early() {
    if (!ub::CfgBool("Modules", "GraphicsEffects", true)) return false;
    enabled.store(ub::CfgInt("Graphics", "FloorReflections", 0) == 1);
    supersampling = ub::CfgInt("Graphics", "Supersampling", 100) > 100;
    installed = ub::RegisterBasePass({Before, After}) &&
        ub::HookFn(0x00CE15B0, (void*)FloorBatch, (void**)&original,
                   "\x55\x8B\x6C\x24\x10\x56", 6, "floor lightmapped batch");
    if (installed) ub::RegisterEffect({Want, Render, nullptr, nullptr, Reset});
    return installed;
}
void Ready() {
    ub::RegisterMenuSetting("Graphics", "FloorReflections", [](const char* value) {
        enabled.store(!strcmp(value, "1"));
        ub::Log("FloorReflections: live %d", int(enabled.load()));
    });
    ub::Log("FloorReflections: %d", int(enabled.load()));
}
UB_MODULE(floors, "FloorReflections", Early, Ready, nullptr, nullptr);
#endif
} // namespace
