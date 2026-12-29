#define UB_FLOOR_TEST
#include "../src/render/floor_reflections.cpp"
#include <initializer_list>
#include <cassert>
#include <cstdio>

namespace {
constexpr uintptr_t StaticMeshComponent = 0x01AC6A08;
void Identity() {
    const auto office = Lookup("P_SP01.BSPMaterials.M_SP01_FloorTexture_02");
    assert(office.uv.x == 2 && office.weight == .60f);
    assert(office.contrast > Lookup("P_SP09.BSPMaterials.M_LobbyFloor_04c").contrast);
    assert(Lookup("i_Mall.BSPMaterials.M_MallFloor_02").uv.x < 0);
    assert(Lookup("P_SP09.BSPMaterials.M_LobbyFloor_04b").uv.y == .25f);
    assert(!Lookup("P_SP09.InstanceMats.M_LobbyFloor_02_Black").uv.x);
    assert(Lookup("I_OFFICE.BSPMaterials.MI_OfficeFloor_02").weight > 0);
    assert(Lookup("P_SP09.BSPMaterials.M_LobbyFloor_04c").weight > 0);
    assert(!Lookup("i_StormDrain.StormDrainFloor_01.MI_StormDrainFloor_01_WET").weight);
    assert(!Lookup("i_StormDrain.BSPMaterials.M_DrainFloor_01").weight);
    assert(!Lookup("i_SubWay.BSPMaterials.MI_SubwayFloor").weight);
    assert(!Lookup("MI_OfficeFloor_02").weight);
    assert(!Lookup("i_Office.BSPMaterials.MI_OfficeFloor_02_Glass").weight);
    assert(!Lookup("i_StormDrain.BSPMaterials.M_DrainWater_02").weight);
    assert(!Lookup("P_SP01.SP01_LobbyFloor_01.M_SP01_LobbyFloor_01").weight);
    assert(!Lookup("i_Mall.MallFloorLips.M_MallLip_02").weight);
    assert(!Lookup("P_SP09.BSPMaterials.M_LobbyFloor_02").weight);
    assert(Lookup("P_sp09.InstanceMats.M_LobbyFloor_02_Black").component == ModelComponent);
    assert(!Lookup("P_SP01.BSPMaterials.M_SP01_FloorTexture_01").component);
    assert(!Material(nullptr));
    unsigned owner[160]{}, proxy[4]{};
    for (bool instance : {false, true}) {
        unsigned back = instance ? 0x78 : 0x238;
        proxy[0] = instance ? 0x01C7FE58 : 0x01C88F54;
        At<void*>(proxy, instance ? 8 : 4) = owner;
        owner[0] = instance ? 0x01C7FE70 : 0x01AF1370;
        At<void*>(owner, back) = proxy;
        assert(Material(proxy) == owner);
        At<void*>(owner, back) = nullptr;
        assert(!Material(proxy));
        At<void*>(owner, back) = proxy;
        ++owner[0];
        assert(!Material(proxy));
        ++proxy[0];
        assert(!Material(proxy));
    }
}

void Bounds() {
    unsigned mesh[64]{}, primitive[32]{}, view[128]{};
    assert(!InRange(mesh, view, ModelComponent, {}));
    At<void*>(mesh, 0xD8) = primitive;
    assert(!InRange(mesh, view, ModelComponent, {}));
    uintptr_t type = ModelComponent;
    At<void*>(primitive, 0x0C) = &type;
    auto& eye = At<float[3]>(view, 0x1D0);
    auto& center = At<float[3]>(primitive, 0x2C);
    auto& extent = At<float[3]>(primitive, 0x38);
    eye[0] = -8000;
    eye[2] = 140;
    center[0] = eye[0];
    assert(InRange(mesh, view, ModelComponent, {}));
    assert(!InRange(mesh, view, StaticMeshComponent, {}));
    type = StaticMeshComponent;
    assert(InRange(mesh, view, StaticMeshComponent, {}));
    assert(!InRange(mesh, view, ModelComponent, {}));
    type = ModelComponent;
    center[0] += Range + 5;
    assert(!InRange(mesh, view, ModelComponent, {}));
    extent[0] = 200;
    assert(InRange(mesh, view, ModelComponent, {}));
    center[1] = Range * .7f;
    assert(!InRange(mesh, view, ModelComponent, {}));  // each axis passes independently, the corner does not
    center[1] = 0;
    center[2] = eye[2] - DropLimit;
    assert(!InRange(mesh, view, ModelComponent, {}));
    extent[2] = 12;
    assert(InRange(mesh, view, ModelComponent, {}));
    center[2] = eye[2] + extent[2];
    assert(!InRange(mesh, view, ModelComponent, {}));

    auto& m = At<float[16]>(view, 0x50);
    auto& proj = At<float[16]>(view, 0x90);
    At<float>(view, 0x1DC) = 1;
    proj[0] = 1;
    m[0] = m[5] = m[10] = 1;
    center[2] = eye[2] - 160;
    center[0] = eye[0] + 831 + extent[0];
    assert(InRange(mesh, view, 0, {}));
    assert(!InRange(mesh, view, 0, Reach(view)));
    proj[8] = .4f;
    assert(!InRange(mesh, view, 0, Reach(view)));
    center[0] = eye[0] + Lateral + extent[0];
    assert(InRange(mesh, view, 0, Reach(view)));
    type = StaticMeshComponent;
    center[0] = eye[0] + 210;
    assert(InRange(mesh, view, 0, Reach(view)));
    center[0] = eye[0] + 3200;
    assert(!InRange(mesh, view, 0, Reach(view)));

    // Check every emitted world-space ray inside the radius, including roll
    // and asymmetric horizontal projections at wide and narrow fields of view.
    for (float f : {.48f, 1.f, 2.8f}) for (float shift : {-.55f, 0.f, .35f})
    for (int i = -18; i <= 18; ++i) for (float roll : {-.3f, 0.f, .8f}) {
        proj[0] = f;
        proj[8] = shift;
        const float a = .17f*i, c = cosf(a), s = sinf(a), cr = cosf(roll), sr = sinf(roll);
        m[0] = c*cr; m[1] = -c*sr; m[2] = -s;
        m[4] = s*cr; m[5] = -s*sr; m[6] = c;
        Reach reach(view);
        for (float u : {-1.f, -.5f, 0.f, .8f, 1.f}) for (float y : {-1.2f, 0.f, .7f}) {
            float x = (u-shift)/f;
            float z = Range / sqrtf(1 + x*x + y*y);
            if (fabsf(x*z) > Lateral) z = Lateral / fabsf(x);
            assert(fabsf((m[0]*x + m[1]*y + m[2])*z) <= reach.x);
            assert(fabsf((m[4]*x + m[5]*y + m[6])*z) <= reach.y);
        }
    }
}

// Only the D3D methods used by a saved batch. Each Get that returns an object
// holds a reference, including when the *next* call fails.
void* methods[119]{};
struct Resource { void** table = methods; } dev, vb, ib, vs, decl, map;
D3DRESOURCETYPE normalType;
void* bound;
UINT refs, draws, badStream, usedStreams, binds;
bool failBind;
ULONG WINAPI Release(void*) { assert(refs); return --refs; }
HRESULT WINAPI ReadMap(void*, DWORD slot, void** tex) {
    assert(slot == 3); ++refs; *tex = &map; return S_OK;
}
D3DRESOURCETYPE WINAPI MapType(void* tex) { assert(tex == &map); return normalType; }
HRESULT WINAPI BindMap(void*, DWORD slot, void* tex) {
    assert(slot == 2); bound = tex; return S_OK;
}
HRESULT WINAPI StreamGet(void*, UINT s, void** buffer, UINT* offset, UINT* stride) {
    if (s == badStream) return E_FAIL;
    *offset = s * 4;
    *stride = 20;
    *buffer = &vb;
    ++refs;
    return S_OK;
}
HRESULT WINAPI StreamSet(void*, UINT s, void* buffer, UINT offset, UINT stride) {
    ++binds;
    assert(buffer == &vb && offset == s * 4 && stride == 20);
    return failBind ? E_FAIL : S_OK;
}
template<Resource* T> HRESULT WINAPI Get(void*, void** out) { ++refs; *out = T; return S_OK; }
template<Resource* T> HRESULT WINAPI Set(void*, void* object) { assert(object == T); return S_OK; }
HRESULT WINAPI Elements(void*, D3DVERTEXELEMENT9* e, UINT* count) {
    assert(*count > usedStreams);
    *count = usedStreams + 1;
    for (UINT i = 0; i < usedStreams; ++i)
        e[i] = {WORD(i), 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_TEXCOORD, BYTE(i)};
    e[usedStreams] = D3DDECL_END();
    return S_OK;
}
DWORD depthBias, slopeBias;
UINT biasWrites;
bool failBiasRead, failBiasWrite;
HRESULT WINAPI ReadState(void*, DWORD state, DWORD* value) {
    if (state == D3DRS_DEPTHBIAS) {
        if (failBiasRead) return E_FAIL;
        *value = depthBias;
        return S_OK;
    }
    if (state == D3DRS_SLOPESCALEDEPTHBIAS) { *value = slopeBias; return S_OK; }
    assert(state == D3DRS_CULLMODE); *value = D3DCULL_CW; return S_OK;
}
HRESULT WINAPI SetState(void*, DWORD state, DWORD value) {
    if (state == D3DRS_DEPTHBIAS) {
        if (failBiasWrite) return E_FAIL;
        depthBias = value;
        ++biasWrites;
        return S_OK;
    }
    if (state == D3DRS_SLOPESCALEDEPTHBIAS) { slopeBias = value; ++biasWrites; return S_OK; }
    assert(state == D3DRS_CULLMODE && value == D3DCULL_CW); return S_OK;
}
HRESULT WINAPI ReadVS(void*, UINT slot, float* data, UINT n) {
    assert(slot == 0 && n == Registers);
    for (UINT i = 0; i < n * 4; ++i) data[i] = float(i);
    return S_OK;
}
HRESULT WINAPI WriteVS(void*, UINT slot, const float* data, UINT n) {
    assert(slot == 0 && n == Registers);
    for (UINT i = 0; i < n * 4; ++i) assert(data[i] == float(i));
    return S_OK;
}
HRESULT WINAPI WritePS(void*, UINT slot, const float* data, UINT n) {
    assert(slot == 5 && n == 1 && data[0] == .12f && data[3] == .23f);
    return S_OK;
}
HRESULT WINAPI Indexed(void*, D3DPRIMITIVETYPE type, INT base, UINT min, UINT size, UINT first, UINT count) {
    assert(type == D3DPT_TRIANGLELIST && !base && min == 5 && size == 7 && first == 12 && count == 3);
    ++draws;
    return S_OK;
}
void Replay() {
    methods[2] = (void*)Release; methods[4] = (void*)Elements;
    methods[10] = (void*)MapType; methods[64] = (void*)ReadMap; methods[65] = (void*)BindMap;
    methods[57] = (void*)SetState; methods[58] = (void*)ReadState;
    methods[82] = (void*)Indexed;
    methods[87] = (void*)Set<&decl>; methods[88] = (void*)Get<&decl>;
    methods[92] = (void*)Set<&vs>; methods[93] = (void*)Get<&vs>;
    methods[94] = (void*)WriteVS; methods[95] = (void*)ReadVS;
    methods[100] = (void*)StreamSet; methods[101] = (void*)StreamGet;
    methods[104] = (void*)Set<&ib>; methods[105] = (void*)Get<&ib>;
    methods[109] = (void*)WritePS;
    auto d = (IDirect3DDevice9*)&dev;
    unsigned mesh[64]{};
    At<unsigned>(mesh, 0xB0) = 12;
    At<unsigned>(mesh, 0xB4) = 3;
    At<unsigned>(mesh, 0xB8) = 5;
    At<unsigned>(mesh, 0xBC) = 11;
    auto& batch = frame.draws[0];
    usedStreams = Streams;
    for (badStream = 0; badStream < Streams; ++badStream) {
        assert(!batch.Save(d, mesh, {.12f, .23f}));
        batch.Release();
        assert(!refs);
    }
    usedStreams = Streams + 1;
    assert(!batch.Save(d, mesh, {.12f, .23f}));
    batch.Release();
    assert(!refs);
    usedStreams = badStream = 1;
    failBiasRead = true;
    assert(!batch.Save(d, mesh, {.12f, .23f}));
    batch.Release();
    assert(!refs);
    failBiasRead = false;
    assert(batch.Save(d, mesh, {.12f, .23f}) && refs == 4);
    frame.n = 1;
    failBind = true;
    assert(!batch.Apply(d) && !draws);
    failBind = false;
    // The flight's world pass used zero bias. At the first turn the device
    // sometimes entered the replay with -0.00001 left by an intervening draw.
    depthBias = 0xb727c5ac;
    slopeBias = 0x3f800000;
    Geometry incoming{};
    assert(incoming.Read(d));
    failBiasWrite = true;
    assert(!batch.Apply(d) && !draws);
    failBiasWrite = false;
    biasWrites = 0;
    assert(batch.Apply(d) && draws == 1);
    assert(!depthBias && !slopeBias && biasWrites == 2);
    assert(batch.Bind(d, &batch) && biasWrites == 2);
    assert(incoming.Bind(d, nullptr) && depthBias == 0xb727c5ac && slopeBias == 0x3f800000);
    assert(batch.Bind(d, &incoming) && !depthBias && !slopeBias);
    Drop(incoming.indices);
    auto& second = frame.draws[1];
    assert(second.Save(d, mesh, {.12f, .23f}, batch.input) && refs == 5);
    frame.n = 2;
    failBind = true;
    assert(second.Apply(d, &batch) && draws == 2 && binds == 3);
    assert(!second.Apply(d) && draws == 2 && binds == 4);
    failBind = false;
    assert(second.Apply(d) && draws == 3 && binds == 5);
    frame.overflow = true;
    frame.Clear();
    assert(!refs && !frame.n && !frame.overflow);
    for (auto type : {D3DRTYPE_TEXTURE, D3DRTYPE_CUBETEXTURE}) {
        normalType = type;
        assert(batch.Save(d, mesh, {.12f, .23f, {2, 2}}) && batch.Apply(d));
        assert(bound == (type == D3DRTYPE_TEXTURE ? &map : nullptr));
        assert(batch.input->uv.x == (bound ? 2 : 0));
        batch.Release();
        assert(!refs);
    }
    At<unsigned>(mesh, 0xB4) = ~0u;
    assert(!batch.Save(d, mesh, {.12f, .23f}) && !refs);
    At<unsigned>(mesh, 0xB4) = 3;
    At<unsigned>(mesh, 0xBC) = 2;
    assert(!batch.Save(d, mesh, {.12f, .23f}) && !refs);
}

// Compare the shader's linear screen parameter with a direct three-dimensional
// projection. Include rolled views, off-axis frusta and non-square targets.
void Projection() {
    for (double pitch : {-.4, -.1, 0., .2}) for (double roll : {-.3, 0., .4})
    for (double x : {-.7, .1, .6}) for (double y : {-.6, -.3, -.1}) {
        double nx = sin(roll)*cos(pitch), ny = cos(roll)*cos(pitch), nz = sin(pitch);
        double down = -(nx*x + ny*y + nz);
        if (down <= .025) continue;
        double rx = x + 2*down*nx, ry = y + 2*down*ny, rz = 1 + 2*down*nz;
        assert(fabs(nx*rx + ny*ry + nz*rz - down) < 1e-12);
        if (rz < .08) continue;
        for (double z : {44., 215., 1300.}) for (double s : {10., 80., 1030.}) {
            double d = z + rz*s;
            double t = s / d;
            double u = .48 + .57*x + .57*(rx-x*rz)*t;
            double v = .55 - 1.02*y - 1.02*(ry-y*rz)*t;
            assert(fabs(u - (.48 + .57*(x*z + s*rx)/d)) < 1e-12);
            assert(fabs(v - (.55 - 1.02*(y*z + s*ry)/d)) < 1e-12);
            assert(fabs(t - (1 - z/d)/rz) < 1e-12);
            assert(fabs(z/(1 - t*rz) - d) < 1e-8);
        }
    }
}
}
int main() {
    Identity();
    Bounds();
    Replay();
    Projection();
    puts("floor paths, proxy identity, draw ranges, COM lifetime and reflected projection passed");
}
