// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#include "../src/render/reflections.cpp"
#include <cassert>
#include <cstdio>

namespace ub {
const char* path;
void ObjectPath(const void*, char* out, size_t cap) { strcpy_s(out, cap, path); }
}

namespace {
constexpr Size hd{2560, 1440}, facade{1280, 720}, lcd{512, 256};
void Sizes() {
    assert(Target(facade, hd, hd, 0) == facade);
    assert(Target(facade, hd, hd, 1) == hd);
    assert(Target(lcd, hd, hd, 1) == facade);
    assert(Target(lcd, hd, hd, 2) == hd);
    assert(Target(lcd, facade, hd, 1) == (Size{1024, 512}));
    assert(Target(lcd, hd, facade, 2) == facade);
    assert(Target(lcd, {3441, 1441}, {4096, 2160}, 1) == (Size{1721, 721}));
    assert(Target(facade, {800, 600}, hd, 2) == facade);
    assert(Target(facade, hd, {}, 1) == facade);
    assert(Target(lcd, hd, hd, 3) == lcd);
    for (Size asset : {lcd, facade}) for (UINT w = 1280; w <= 8192; w += 17) {
        Size screen{w, w * 9 / 16};
        auto s = Target(asset, screen, screen, 1);
        assert(s.w >= asset.w && s.h >= asset.h && s.w <= w && s.h <= screen.h);
        assert(Target(asset, screen, screen, 2) == screen);
    }
}

// Minimal COM methods used by Replace. Each texture and level contributes
// one owned reference. Fail every allocation in turn.
int live, creates, fail;
struct Mock {
    void** vt;
    D3DSURFACE_DESC d;
    ULONG refs = 1;
    Mock(void** table, D3DSURFACE_DESC desc) : vt(table), d(desc) { ++live; }
};
ULONG WINAPI Keep(Mock* m) { return ++m->refs; }
ULONG WINAPI Drop(Mock* m) { if (--m->refs) return m->refs; delete m; --live; return 0; }
HRESULT WINAPI Desc(Mock* m, D3DSURFACE_DESC* d) { *d = m->d; return S_OK; }
HRESULT WINAPI LevelDesc(Mock* m, UINT level, D3DSURFACE_DESC* d) { assert(!level); return Desc(m, d); }
DWORD WINAPI Levels(Mock*) { return 1; }
HRESULT WINAPI Level(Mock* m, UINT level, IDirect3DSurface9** out) {
    assert(!level);
    if (++creates == fail) return E_FAIL;
    static void* table[13]{};
    table[1] = (void*)Keep;
    table[2] = (void*)Drop;
    table[12] = (void*)Desc;
    *out = (IDirect3DSurface9*)new Mock(table, m->d);
    return S_OK;
}
HRESULT WINAPI Create(void*, UINT w, UINT h, UINT levels, DWORD flags, D3DFORMAT fmt,
                      D3DPOOL pool, IDirect3DTexture9** out, HANDLE* shared) {
    assert(levels == 1 && flags == D3DUSAGE_RENDERTARGET && pool == D3DPOOL_DEFAULT && !shared);
    if (++creates == fail) return D3DERR_OUTOFVIDEOMEMORY;
    static void* table[19]{};
    table[2] = (void*)Drop;
    table[13] = (void*)Levels;
    table[17] = (void*)LevelDesc;
    table[18] = (void*)Level;
    *out = (IDirect3DTexture9*)new Mock(table, {fmt, D3DRTYPE_TEXTURE, flags, pool, D3DMULTISAMPLE_NONE, 0, w, h});
    return S_OK;
}
void __fastcall Ref(void*, void*, void*) {} // engine handles owned by the fixture
void Probe(void* probe, void* actor, void* owner, float farDistance, float maxUpdate) {
    char component[0x90]{};
    At<BYTE>(component, 0x60) = 2; // LitNoShadows
    auto flags = ((UINT64(__thiscall*)(void*))0xF95D80)(component);
    assert(flags == 0x040233C213003202ull);
    float color[4]{}, plane[4]{0, 0, 1, 4};
    using Init = void(__thiscall*)(void*, void*, void*, UINT64*, float*, float, void*, void*, int, float, float, float*, float, int);
    ((Init)0xF97C70)(probe, actor, owner, &flags, color, 1000.f, nullptr, nullptr, 0, maxUpdate, maxUpdate, plane, farDistance, 0);
    assert(At<float>(probe, 0x50) == farDistance * farDistance);
}
void Gate() {
    char probe[0x58]{}, actor[0x1d0]{}, view[0x250]{}, family[0x40]{};
    void* views[]{view};
    At<void*>(family, 0) = views;
    At<int>(family, 4) = 1;
    auto due = (int(__thiscall*)(void*, void*))0xF96860;
    float& now = At<float>(family, 0x1C);
    for (float farDistance : {2000.f, 10000.f, 1.e8f}) {
        Probe(probe, actor, nullptr, farDistance, farDistance == 1.e8f ? 20000.f : 0.f);
        now = 1;
        At<float>(view, 0x1D0) = 20000;
        assert(due(probe, family));
        At<float>(view, 0x1D0) = 20001;
        assert(bool(due(probe, family)) == (farDistance != 1.e8f));
    }
    At<float>(view, 0x1D0) = 0;
    // While paused the stock probe is idle. A preview or rollback must
    // produce just one picture, even when returning to Original.
    At<float>(probe, 0x28) = now;
    for (auto choice : {"2", "1", "0"}) {
        Preview(choice);
        assert(Due(probe, nullptr, family));
        assert(!Due(probe, nullptr, family));
        assert(At<float>(probe, 0x28) == now && At<float>(probe, 0x30) == .001f);
    }
    Preview("1");
    At<float>(view, 0x1D0) = 20001;
    assert(!Due(probe, nullptr, family));
    At<float>(view, 0x1D0) = 0;
    mode = 0;
    for (int hz : {30, 62, 144, 512, 750, 960, 1000, 1200, 2000}) {
        auto& previous = At<float>(probe, 0x28);
        previous = 0;
        int hits = 0;
        for (int i = 0; i < hz; ++i) {
            now = float(10.0 + double(i) / hz);
            if (due(probe, family)) { ++hits; previous = now; }
        }
        printf("stock time gate %d Hz, %d eligible updates in [10,11) s\n", hz, hits);
        if (hz < 1000) assert(hits == hz);
        if (hz == 1200) assert(hits == hz / 2);
        previous = 0;
        mode = 1;
        for (int i = 0; i < hz; ++i) {
            now = float(10.0 + double(i) / hz);
            assert(Due(probe, nullptr, family));
            assert(At<float>(probe, 0x30) == .001f);
            previous = now;
            assert(!Due(probe, nullptr, family));
        }
        now += .0001f;
        At<float>(view, 0x1D0) = 20001;
        assert(!Due(probe, nullptr, family));
        At<float>(view, 0x1D0) = 0;
        mode = 0;
        assert(!Due(probe, nullptr, family));
    }
}
// Let the original probe build the mirrored view, copy it to its renderer
// and resolve it. Inspect the viewport in place of submitting any drawing.
Size viewport;
int draws;
bool enlarged;
void __fastcall Inspect(void* renderer, void*) {
    ++draws;
    assert((ub::enlargedMirrorRenderer == renderer) == enlarged);
    auto v = At<void*>(renderer, 0x44);
    assert(v && At<int>(v, 0x34) == 0 && At<int>(v, 0x38) == 0);
    assert(At<Size>(v, 0x3C) == viewport && At<Size>(renderer, 0xA0) == viewport);
    assert(At<float>(v, 0x244) == 2000.f * 2000.f);
    assert(At<float>(v, 0x230) == .5f * viewport.w / hd.w);
    assert(At<float>(v, 0x234) == -.5f * viewport.h / hd.h);
}
void Viewports(void* res, void* owner, bool pair) {
    alignas(16) char probe[0x58]{}, actor[0x1D0]{}, view[0x250]{}, renderer[0x110]{};
    Probe(probe, actor, owner, 2000, 0);
    At<unsigned>(res, 0x10) |= 1; // initialized
    void* views[]{view};
    At<void*>(renderer, 4) = views;
    At<int>(renderer, 8) = 1;
    At<float>(view, 0x1D8) = 16;
    for (int n : {0, 20, 40, 60}) At<float>(view, 0x50 + n) = 1;
    for (int n : {0, 20, 40, 44}) At<float>(view, 0x90 + n) = 1;
    At<float>(view, 0xC8) = -1;
    for (int m : {0, 1, 2}) for (UINT scale : {1, 2}) {
        auto size = Target(pair ? lcd : facade, hd, hd, m);
        enlarged = size != (pair ? lcd : facade);
        viewport = {size.w / scale, size.h / scale};
        At<Size>(view, 0x3C) = {hd.w / scale, hd.h / scale};
        At<float>(renderer, 0x20) += .01f;
        draws = 0;
        mode = m;
        ((void(__thiscall*)(void*, void*))0xF9BC80)(probe, renderer);
        assert(draws == 1 && At<Size>(owner, 0xBC) == size && !ub::enlargedMirrorRenderer);
    }
    // A new setting does not allocate behind the plane. This probe's plane is Z=4.
    mode = 0;
    draws = 0;
    At<float>(view, 0x1D8) = -97;
    At<float>(renderer, 0x20) += .01f;
    ((void(__thiscall*)(void*, void*))0xF9BC80)(probe, renderer);
    assert(!draws && At<Size>(owner, 0xBC) == hd);
    mode = 2;
}
void Lifecycle(bool pair, D3DFORMAT fmt) {
    void* table[24]{};
    table[23] = (void*)Create;
    void** vtable = table;
    auto dev = (IDirect3DDevice9*)&vtable;
    Size asset = pair ? lcd : facade;
    alignas(8) char owner[0xD8]{}, res[0x64]{};
    ((void(__thiscall*)(void*, void*))0xE7F4D0)(res, owner);
    At<uintptr_t>(owner, 0) = 0x1C89188;
    At<void*>(owner, 0xB4) = res;
    At<unsigned>(owner, 0xB8) = pair ? 2 : 0;
    auto& size = At<Size>(owner, 0xBC);
    size = asset;
    Texture a{0x1DBF59C, 1}, b{0x1DBF59C, 1};
    Surface s{};
    At<void*>(res, 0x34) = &s.read;
    At<void*>(res, 0x50) = &a.flags;
    for (auto tex : {&a, &b}) {
        if (!pair && tex == &b) continue;
        assert(SUCCEEDED(dev->CreateTexture(size.w, size.h, 1, D3DUSAGE_RENDERTARGET,
                                           fmt, D3DPOOL_DEFAULT, &tex->texture, nullptr)));
    }
    auto write = pair ? &b : &a;
    IDirect3DSurface9* level{};
    assert(SUCCEEDED(write->texture->GetSurfaceLevel(0, &level)));
    using InitSurface = void(__thiscall*)(Surface*, Texture*, void*, Texture*, IDirect3DSurface9*);
    ((InitSurface)0x18AEBA0)(&s, &a, res + 0x50, write, level);
    level->Release();
    assert(Binding(res, pair) == &s && !Binding(res, !pair));
    int refs = pair ? 3 : 2;
    auto first = a.texture;
    auto original = s.level;
    for (fail = 1; fail <= refs; ++fail) {
        creates = 0;
        Resize(owner, res, dev, hd, hd, 2);
        assert(live == refs && a.texture == first && s.level == original && size == asset && creates == fail);
        Resize(owner, res, dev, hd, hd, 2);
        assert(creates == fail);
        Forget(res);
    }
    creates = fail = 0;
    s.cube = owner;
    Resize(owner, res, dev, hd, hd, 1);
    assert(!creates && size == asset);
    Forget(res);
    s.cube = nullptr;
    char probe[0x58]{}, rhi[0x20]{};
    Probe(probe, nullptr, owner, 2000, 0);
    void* rhiMethods[128]{};
    rhiMethods[0x7C / 4] = (void*)0x18B8F90;
    rhiMethods[0x18C / 4] = rhiMethods[0x1D8 / 4] = (void*)Ref;
    At<void*>(rhi, 0) = rhiMethods;
    At<void*>(rhi, 0x10) = dev;
    ub::Global<void*>(0x1FF8AF0) = rhi;
    ub::Global<Size>(0x1FFCC1C) = hd;
    Surface back{};
    At<void*>(rhi, 0x14) = &back;
    void* methods[13]{};
    methods[12] = (void*)Desc;
    Mock output(methods, {fmt, D3DRTYPE_SURFACE, 0, D3DPOOL_DEFAULT, D3DMULTISAMPLE_NONE, 0, hd.w, hd.h});
    back.level = (IDirect3DSurface9*)&output;
    ++refs;
    // At this point the existing target is valid and the deferred clear
    // isn't registered yet. Test the initial size change and original call.
    mode = 1;
    ub::path = "CH_Whiteroom.T_jocMirrorTest";
    BeforeClear(res + 0x38, nullptr, 1);
    assert(size == asset);
    ub::path = pair ? "M_Reflections.SP06.T_TrainingFacilityMonitorReflection_01_R" :
               fmt == D3DFMT_A8R8G8B8 ? "M_SP01.T_EdgeReflection_01_R" : "UI_City.T_CityReflection_01_R";
    BeforeClear(res + 0x38, nullptr, 1);
    assert(size == Target(asset, hd, hd, 1) && live == refs);
    assert(ub::Global<void*>(0x1FFEC00) == res + 0x3C && At<int>(res, 0x48) == 1);
    ((void(__thiscall*)(void*))0xF3ECB0)(res + 0x38);
    assert(!ub::Global<void*>(0x1FFEC00));
    float originalMatrix[16]{}, matrix[16]{};
    auto stock = (void(__thiscall*)(void*, void*))0xF960B0;
    stock(originalMatrix, probe + 0x40);
    for (int m : {0, 1, 2, 0, 2}) {
        Size want = Target(asset, hd, hd, m);
        mode = m;
        Mirror(matrix, nullptr, probe + 0x40);
        assert(!memcmp(matrix, originalMatrix, sizeof matrix));
        assert(size == want && live == refs);
        auto extent = [](void* obj, unsigned off) { return ((UINT(__thiscall*)(void*))ub::VT(obj, off))(obj); };
        assert(extent(res, 0x20) == want.w && extent(res, 0x24) == want.h);
        assert(extent(res + 0x30, 8) == want.w && extent(res + 0x30, 12) == want.h);
        int calls = creates;
        Resize(owner, res, dev, hd, hd, m);
        assert(creates == calls);
        D3DSURFACE_DESC d{};
        assert(SUCCEEDED(s.level->GetDesc(&d)) && d.Format == fmt && d.Width == size.w && d.Height == size.h);
        assert(Compatible(s.read->texture, d) && Compatible(s.write->texture, d));
        auto drawn = s.write;
        int region[]{0, -1, -1, -1, -1};
        ((void(__thiscall*)(void*, void*, int, int*))0x18B8F90)(rhi, &s.read, 0, region);
        assert(s.read == drawn && Binding(res, pair) == &s && live == refs);
    }
    Viewports(res, owner, pair);
    game::Compare(pair ? "LCD matrix / matrix+hook" : "facade matrix / matrix+hook", 20000,
                  [&] { stock(matrix, probe + 0x40); }, [&] { Mirror(matrix, nullptr, probe + 0x40); });
    Resize(owner, res, dev, {1920, 1080}, hd, 2);
    assert(size == (Size{1920, 1080}));
    Forget(res);
    assert(size == asset);
    s.level->Release();
    a.texture->Release();
    if (pair) b.texture->Release();
    --live; // stack-backed output
    assert(!live);
    ub::Global<void*>(0x1FF8AF0) = nullptr;
}
}
int main() {
    game::Load();
    // The private image has no loader to fill in the view constructor's D3DX import.
    auto math = LoadLibraryExW(L"d3dx9_35.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(math);
    ub::Global<FARPROC>(0x1A8BC4C) = GetProcAddress(math, "D3DXMatrixInverse");
    CHECK(ub::Global<FARPROC>(0x1A8BC4C));
    game::Call(0xF9BCE9, (void*)Due);
    game::Call(0xF9BEEA, (void*)Mirror);
    game::Call(0xF9C2C3, (void*)DrawMirror);
    game::Jump(0xCE6C80, (void*)Inspect);
    Gate();
    Sizes();
    for (bool pair : {false, true}) for (auto fmt : {D3DFMT_A8R8G8B8, D3DFMT_A16B16G16R16F}) Lifecycle(pair, fmt);
    FreeLibrary(math);
    puts("reflection sizes, viewports, resolve swaps, mode changes, failure and reset passed");
}
