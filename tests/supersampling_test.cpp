// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#define SUPERSAMPLING_TEST
#include "../src/render/supersampling.cpp"
#include "../src/render/scene_targets.cpp"
#include "../src/render/scale.cpp"
#include "../src/render/mirrors.h"
namespace ss = supersampling;

namespace ub {
void* FindObject(const char*, const char*) { return nullptr; }
bool IsA(const void* o, const void* c) { return o == c; }
}

namespace {
void Settings() {
    CHECK(ss::Early() && !ss::install && !ss::enabled && ss::percent == 100);
    CHECK(Early() && !installed);
    CHECK(Compatible() && ss::Compatible());
    auto table = Global<uintptr_t>(0xCEA5E7);
    CHECK(table == 0x1C54F60 && !memcmp((void*)(table + 4), ss::callbacks, 8));
    for (auto site : {0xCEA5E7, 0x1C54F64, 0x1C54F68, 0xCEA880, 0xCEA330, 0x10666B9, 0xCE7EF7}) {
        Global<unsigned char>(site) ^= 1;
        CHECK(!ss::Compatible());
        Global<unsigned char>(site) ^= 1;
    }
    for (int v : {-1, 0, 99, 101, 149, 201, INT_MAX}) CHECK(ss::Choice(v) == 100);
    for (int v : {100, 125, 150, 175, 200}) CHECK(ss::Choice(v) == v);
    ss::Size hd{2560,1440}, uhd{3840,2160};
    auto ok = [](ss::Size) { return true; };
    CHECK(ss::Select(200, hd, {4096,4096}, ok) == 150);
    CHECK(ss::Select(200, uhd, {4096,4096}, ok) == 100);
    CHECK(ss::Select(200, uhd, {8192,4096}, ok) == 175);
    CHECK(ss::Select(200, uhd, {8192,8192}, ok) == 200);
    CHECK(ss::Select(175, hd, {8192,8192}, [](ss::Size s) { return s.w < 3800; }) == 125);
    CHECK(ss::Select(200, hd, {8192,8192}, [](ss::Size) { return false; }) == 100);
}

void Views() {
    for (Rect r : {Rect{0,0,2560,1440}, {0,0,3840,2160}, {0,0,3440,1440}, {0,0,1366,768}, {440,0,2560,1440}, {0,60,1920,1080}}) {
        for (int top : {125, 150, 175, 200}) {
            Ladder l = Sizes(r, 67, top);
            Picture p{l, l.maximum, 9};
            Rect s = l.Scene(p.size);
            CHECK(s.w == (r.w * top + 50) / 100 && s.h == (r.h * top + 50) / 100 && !s.x && !s.y);
            char view[0x250]{}, renderer[0x110]{};
            At<int>(renderer, 0x48) = 1;
            SetRectangle(view, r);
            Global<float>(0x1F67608) = .5f;
            Global<int>(0x1FFCC1C) = s.w;
            Global<int>(0x1FFCC20) = s.h;
            ss::percent = top;
            Enlarge(renderer, view, p);
            CHECK(p.Scaled() && !p.Reduced() && At<int>(renderer, 0xA0) == s.w && At<int>(renderer, 0xA4) == s.h);
            CHECK(At<float>(view, 0x2C) == s.w && At<float>(view, 0x30) == s.h);
            CHECK(At<int>(view, 0x3C) == s.w && At<int>(view, 0x40) == s.h);
            CHECK(At<float>(view, 0x230) == .5f && At<float>(view, 0x234) == -.5f);
            CHECK(At<float>(view, 0x23C) == (.5f*s.w + .5f)/s.w && At<float>(view, 0x238) == (.5f*s.h + .5f)/s.h);
            activeView = view;
            drawing = p;
            Rect out{};
            CHECK(Upscale(nullptr, nullptr) == 1);
            Destination(nullptr, nullptr, &out.x, &out.y, &out.w, &out.h, 0, 0, float(s.w), float(s.h));
            CHECK(out == r);
            activeView = nullptr;
            SetRectangle(view, r);
            --Global<int>(0x1FFCC1C);
            Enlarge(renderer, view, p);
            CHECK(!p.Scaled() && At<float>(view, 0x2C) == r.w);
            Rect local{0,0,r.w,r.h};
            CHECK(At<Rect>(view, 0x34) == local);
            CHECK(At<float>(view,0x24) == r.x && At<float>(view,0x28) == r.y);
            for (double hz : {30., 62., 144., 240., 700., 1000., 4000.}) {
                Controller control{l.maximum};
                for (int i = 0; i < 100; ++i) control.Measure(l, control.size, 2000/hz, 1/hz, hz);
                CHECK(control.size == l.floor);
                for (int i = 0; i < int(32*hz); ++i) control.Measure(l, control.size, 100/hz, 1/hz, hz);
                CHECK(control.size == l.maximum);
            }
        }
    }
}

void __fastcall Released(void*, void*) {}
void ResolutionChange() {
    game::Jump(0xCEA330, (void*)Released);
    void* targets = (void*)ss::targets;
    ss::enabled = true;
    for (auto screen : {ss::Size{2560,1440}, {3840,2160}, {1920,1080}, {3440,1440}}) {
        ss::native = screen;
        ss::percent = 200;
        ss::Dimensions(targets, ss::enlarged = screen.Scaled(200));
        CHECK(At<ss::Size>(targets, 0x3C) == screen);
        ss::Release(targets, nullptr);
        CHECK(ss::percent == 100 && !ss::enlarged.w && At<ss::Size>(targets, 0x24) == screen);
        CHECK(At<ss::Size>(targets, 0x30) == screen.Filter());
        CHECK(At<ss::Size>(targets, 0x3C) == screen.Half() && At<ss::Size>(targets, 0x48) == screen.Half());
    }
    // A wider viewport can cause Allocate to grow one axis before Release.
    ss::Dimensions(targets, ss::enlarged = ss::native.Scaled(125));
    At<UINT>(targets, 0x24) = 4608;
    ss::Release(targets, nullptr);
    CHECK(At<UINT>(targets, 0x24) == 4608 && At<UINT>(targets, 0x28) == 1440);
    ss::enabled = false;
}

// Run both the actual view constructor and the planar probe, stopping
// just before the graphics calls. In a double-size scene the old ordering
// drew 640 x 360 into the top left corner of a 1280 x 720 reflection.
int __fastcall Width(void*, void*) { return 2560; }
int __fastcall Height(void*, void*) { return 1440; }
void* __fastcall Scene(void* self, void*) { return self; }
void __fastcall EndProbe(void*, void*, void*, int, void*) {}
Rect captured;
void __fastcall Inspect(void* renderer, void*) {
    CHECK(At<int>(renderer, 0x48) == 1);
    captured = At<Rect>(At<void*>(renderer, 0x44), 0x34);
}
void Mirrors() {
    auto math = LoadLibraryExW(L"d3dx9_35.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(math);
    Global<FARPROC>(0x1A8BC4C) = GetProcAddress(math, "D3DXMatrixInverse");
    game::Call(0xCE7C1E, (void*)Copy);
    game::Jump(0xCE6C80, (void*)Inspect);
    void* rhi[36]{};
    rhi[0x7C/4] = (void*)EndProbe;
    void* api = rhi;
    Global<void*>(0x1FF8AF0) = &api;
    void* sceneTable[23]{};
    sceneTable[22] = (void*)Scene;
    void* scene = sceneTable;
    void* targetTable[] = {nullptr, nullptr, (void*)Width, (void*)Height};
    void* target = targetTable;
    for (int step : {-100,125,150,175,200,-150,100}) {
        Rect output = step == 100 ? Rect{0,60,1920,1080} : Rect{0,0,2560,1440};
        const int top = step < 0 ? 200 : step;
        alignas(16) char family[0x40]{}, source[0x250]{}, renderer[0x110]{}, state[0x100]{};
        void* views[] = {source};
        At<void*>(family, 0) = views;
        At<int>(family, 4) = At<int>(family, 8) = At<int>(family, 0x38) = 1;
        At<void*>(family, 0xC) = &target;
        At<void*>(family, 0x10) = &scene;
        At<unsigned>(family, 0x14) = 0x13003202;
        At<float>(family, 0x20) = 5;
        At<void*>(source, 0) = family;
        At<void*>(source, 4) = state;
        for (int i : {0,20,40,60}) At<float>(source, 0x50+i) = 1;
        for (int i : {0,20,40,44}) At<float>(source, 0x90+i) = 1;
        At<float>(source, 0xC8) = -1;
        SetRectangle(source, output);
        auto ladder = Sizes(output, 67, top);
        ss::percent = top;
        auto s = ladder.Scene(ladder.maximum);
        Global<int>(0x1FFCC1C) = s.w;
        Global<int>(0x1FFCC20) = s.h;
        submitting = {source, {ladder, ladder.Fixed(float(std::abs(step))), 1}};
        float matrix[16]{};
        CHECK(ConstructMain(renderer, nullptr, family, nullptr, matrix, 0, 0) == renderer);
        auto v = At<char*>(renderer, 0x44);
        CHECK(v && v != source && At<float>(source, 0x2C) == output.w);
        if (step == 100) {
            // CE7AB0 subtracts the viewport origin from the scene target.
            Rect expected{0,0,1920,1080};
            CHECK(At<float>(v,0x28) == 60 && At<Rect>(v,0x34) == expected);
            for (auto& slot : slots) if (slot.view == v) slot.view = nullptr;
            submitting = {};
            continue;
        }
        CHECK(At<Rect>(v, 0x34) == ladder.Scene(submitting.picture.size));
        CHECK(At<int>(renderer, 0xA0) == 2560 && At<float>(v, 0x2C) == 2560);
        submitting = {};
        alignas(16) char actor[0x1D0]{}, owner[0xD8]{}, resource[0x64]{}, probe[0x58]{};
        At<uintptr_t>(owner, 0) = 0x1C89188;
        At<void*>(owner, 0xB4) = resource;
        At<ss::Size>(owner, 0xBC) = {1280,720};
        At<unsigned char>(owner, 0xC4) = 10;
        ((void(__thiscall*)(void*,void*))0xE7F4D0)(resource, owner);
        At<unsigned>(resource, 0x10) |= 1;
        void* surface[8]{};
        At<void*>(resource, 0x34) = surface+3;
        uint64_t flags = 0x040233C213003202ull;
        float clear[4]{};
        const ub::MirrorPlane plane{{0,0,-1},-100,{-50,-50,100},{50,50,100}};
        using Init = void(__thiscall*)(void*,void*,void*,uint64_t*,float*,float,void*,void*,int,float,float,const ub::MirrorPlane*,float,int);
        ((Init)0xF97C70)(probe,actor,owner,&flags,clear,0,nullptr,nullptr,0,0,0,&plane,18000.f,0);
        captured = {};
        ((void(__thiscall*)(void*,void*))0xF9BC80)(probe, renderer);
        CHECK(captured.w == 1280 * std::abs(step) / top && captured.h == 720 * std::abs(step) / top);
        CHECK(!captured.x && !captured.y);
        for (auto& slot : slots) if (slot.view == v) slot.view = nullptr;
    }
    FreeLibrary(math);
    puts("native probe: 640x360 before, 1280x720 all larger steps, 960x540 at 150/200");
}

// Minimal D3D9 objects with the same method slots. Each new reference can
// fail independently. A failed set must leak nothing and change no binding.
int live, calls, fail;
struct Mock {
    void** table;
    D3DSURFACE_DESC desc;
    Mock(void** t, D3DSURFACE_DESC d) : table(t), desc(d) { ++live; }
};
ULONG WINAPI Drop(Mock* m) { delete m; --live; return 0; }
HRESULT WINAPI Desc(Mock* m, D3DSURFACE_DESC* d) { *d = m->desc; return S_OK; }
HRESULT WINAPI TexDesc(Mock* m, UINT i, D3DSURFACE_DESC* d) { CHECK(i == 0); return Desc(m, d); }
DWORD WINAPI Count(Mock*) { return 1; }
HRESULT Surface(D3DSURFACE_DESC d, IDirect3DSurface9** out) {
    if (++calls == fail) return E_FAIL;
    static void* methods[13]{};
    methods[2] = (void*)Drop; methods[12] = (void*)Desc;
    *out = (IDirect3DSurface9*)new Mock(methods, d);
    return S_OK;
}
HRESULT WINAPI Level(Mock* m, UINT i, IDirect3DSurface9** out) {
    CHECK(i == 0);
    return Surface(m->desc, out);
}
HRESULT WINAPI Create(void*, UINT w, UINT h, UINT n, DWORD usage, D3DFORMAT fmt, D3DPOOL pool, IDirect3DTexture9** out, HANDLE* shared) {
    CHECK(pool == D3DPOOL_DEFAULT && n == 1 && !shared);
    if (++calls == fail) return D3DERR_OUTOFVIDEOMEMORY;
    static void* methods[19]{};
    methods[2] = (void*)Drop; methods[13] = (void*)Count;
    methods[17] = (void*)TexDesc; methods[18] = (void*)Level;
    *out = (IDirect3DTexture9*)new Mock(methods, {fmt, D3DRTYPE_TEXTURE, usage, pool, D3DMULTISAMPLE_NONE, 0, w, h});
    return S_OK;
}
HRESULT WINAPI Separate(void*, UINT w, UINT h, D3DFORMAT fmt, D3DMULTISAMPLE_TYPE samples, DWORD quality, BOOL, IDirect3DSurface9** out, HANDLE*) {
    CHECK(samples == D3DMULTISAMPLE_4_SAMPLES && !quality);
    return Surface({fmt, D3DRTYPE_SURFACE, DWORD(fmt == D3DFMT_D24S8 ? D3DUSAGE_DEPTHSTENCIL : D3DUSAGE_RENDERTARGET),
                    D3DPOOL_DEFAULT, samples, quality, w, h}, out);
}
ss::Size backBuffer;
HRESULT WINAPI BackBuffer(void*, UINT, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9** out) {
    D3DSURFACE_DESC d{};
    d.Width = backBuffer.w;
    d.Height = backBuffer.h;
    return Surface(d,out);
}
HRESULT WINAPI DeviceCaps(void*, D3DCAPS9* caps) {
    caps->MaxTextureWidth = caps->MaxTextureHeight = 8192;
    return S_OK;
}
HRESULT WINAPI CreateShader(void*, const DWORD*, IDirect3DPixelShader9** out) {
    static void* table[] = {nullptr, nullptr, (void*)Drop};
    *out = (IDirect3DPixelShader9*)new Mock(table,{});
    return S_OK;
}
void Buffers(bool msaa, ss::Size window = {}) {
    void* methods[107]{};
    methods[7] = (void*)DeviceCaps; methods[18] = (void*)BackBuffer; methods[106] = (void*)CreateShader;
    methods[23] = (void*)Create; methods[28] = methods[29] = (void*)Separate;
    void* device = methods;
    char local[0x200]{};
    auto self = window.w ? (char*)ss::targets : local;
    ss::Size old{2560,1440}, next{5120,2880};
    if (window.w) {
        memset(self,0,sizeof local);
        backBuffer = window;
        old = {1920,1080};
        next = window.Scaled(150);
    }
    ss::Surface surfaces[10]{};
    ss::Texture textures[20]{};
    int n = 0, k = 0;
    auto bind = [&](unsigned offset, ss::Surface* s) {
        At<void*>(self, offset) = s->read ? &s->read->flags : nullptr;
        At<void*>(self, offset + 4) = &s->read;
    };
    auto add = [&](unsigned offset, ss::Size size, bool pair, bool multi, bool depth) {
        auto& s = surfaces[n++];
        s.table = 0x1DBEBDC;
        auto texture = [&]() {
            auto& t = textures[k++];
            t.table = 0x1DBF59C;
            CHECK(SUCCEEDED(Create(nullptr, size.w, size.h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F,
                                   D3DPOOL_DEFAULT, &t.object, nullptr)));
            return &t;
        };
        if (!depth) {
            s.read = texture();
            s.write = multi ? nullptr : pair ? texture() : s.read;
        }
        CHECK(SUCCEEDED(Surface({depth ? (multi ? D3DFMT_D24S8 : ss::intz) : D3DFMT_A16B16G16R16F,
            D3DRTYPE_SURFACE, DWORD(depth ? D3DUSAGE_DEPTHSTENCIL : D3DUSAGE_RENDERTARGET), D3DPOOL_DEFAULT,
            multi ? D3DMULTISAMPLE_4_SAMPLES : D3DMULTISAMPLE_NONE, 0, size.w, size.h}, &s.level)));
        bind(offset, &s);
        return &s;
    };
    add(0x54, old.Filter(), true, false, false);
    bind(0x6C, add(0x60, old, true, msaa, false));
    add(0x84, old, false, msaa, true);
    auto ui = add(0x18C, old, true, false, false);
    ui->read->object->Release(); ui->read->object = nullptr;
    ui->read = surfaces[1].read; bind(0x18C, ui);
    bind(0xFC, add(0xB4, old, false, msaa, false));
    add(0xD8, old, false, msaa, false);
    add(0xC0, old.Half(), true, false, false);
    add(0xF0, old.Half(), false, false, false);
    if (window.w) {
        // At 16:10 or 21:9 the visible 16:9 scene fills only one axis.
        game::Jump(0xCEA880, (void*)Released);
        game::Jump(0xCEA330, (void*)Released);
        ss::enabled = true;
        ss::requested = 150;
        Global<void*>(0x2079CCC) = &device;
        ss::Dimensions(self, {1280,720});
        ss::Init(self,nullptr);
        CHECK(!ss::shader && ss::percent == 100);
        ss::Dimensions(self, old);
        ss::Init(self,nullptr);
        CHECK(ss::shader && ss::percent == 150 && At<ss::Size>(self,0x24) == next);
        ss::Release(self,nullptr);
        CHECK(!ss::shader && At<ss::Size>(self,0x24) == old);
        ss::enabled = false;
        Global<void*>(0x2079CCC) = nullptr;
    } else {
        const int baseline = live;
        ss::Surface before[10]; ss::Texture prior[20];
        memcpy(before, surfaces, sizeof before); memcpy(prior, textures, sizeof prior);
        for (int i = 1; ; ++i) {
            calls = 0; fail = i;
            bool ok;
            {
                ss::Replacement pending{(IDirect3DDevice9*)&device};
                ok = pending.Prepare(self, old, next);
                if (ok) {
                    CHECK(calls == i - 1);
                    pending.textures.Commit();
                    pending.surfaces.Commit();
                }
            }
            CHECK(live == baseline);
            if (ok) break;
            CHECK(calls == i && !memcmp(before, surfaces, sizeof before) && !memcmp(prior, textures, sizeof prior));
        }
        printf("%s: rollback for all %d failures, aliases and references preserved\n", msaa ? "MSAA" : "INTZ", calls);
        fail = 0;
    }
    for (int i = 0; i < n; ++i) {
        D3DSURFACE_DESC d{};
        CHECK(SUCCEEDED(surfaces[i].level->GetDesc(&d)));
        CHECK(d.Width == (i == 0 ? next.Filter().w : i >= 6 ? next.Half().w : next.w));
        CHECK(d.Height == (i == 0 ? next.Filter().h : i >= 6 ? next.Half().h : next.h));
        surfaces[i].level->Release();
    }
    for (auto& t : textures) if (t.object) t.object->Release();
    CHECK(!live);
}

int draws, queries, releases;
void __cdecl DrawQuad(ss::Quad) { ++draws; }
HRESULT WINAPI GetConstants(void*, UINT, float*, UINT) { ++queries; return E_FAIL; }
ULONG WINAPI DropShader(void*) { ++releases; return 0; }
void NativeResolve() {
    game::Jump(0x10C5B30, (void*)DrawQuad);
    game::Jump(0xCEA880, (void*)Released);
    void* methods[111]{};
    methods[110] = (void*)GetConstants;
    void* device = methods;
    void* pixel[] = {nullptr, nullptr, (void*)DropShader};
    void* shader = pixel;
    ss::enabled = ss::resolving = true;
    ss::shader = (IDirect3DPixelShader9*)&shader;
    auto& current = Global<void*>(0x2079CCC);
    current = &device;
    ss::Resolve({0,0,1920,1080,0,0,1920,1080,1920,1080,2880,1620});
    CHECK(draws == 1 && queries == 0);
    ss::Resolve({0,0,1920,1080,0,0,2880,1620,1920,1080,2880,1620});
    CHECK(draws == 2 && queries == 1);
    current = nullptr;
    At<ss::Size>((void*)ss::targets, 0x24) = {};
    ss::Init((void*)ss::targets, nullptr);
    CHECK(!ss::shader && releases == 1);
    ss::enabled = ss::resolving = false;
}

void Filter() {
    for (int i = 100; i <= 200; ++i) for (int x = 0; x < 2560; ++x) {
        double scale = i / 100., start = x * scale, first = 1 - (start - floor(start));
        double weights[] = {first, std::min(1., scale-first), std::max(0., scale-first-1)};
        double sum = 0;
        for (int tap = 0; tap < 3; ++tap) {
            double a = floor(start) + tap;
            double covered = std::max(0., std::min(a+1, start+scale)-std::max(a,start));
            CHECK(std::abs(weights[tap]-covered) < 1e-9 && weights[tap] >= 0);
            sum += weights[tap];
        }
        CHECK(std::abs(sum - scale) < 1e-9);
    }
    for (double value : {0., .01, .05, .5, 1., 1.8, 3.}) {
        double l = value < .04045 ? value/12.92 : pow((value+.055)/1.055, 2.4);
        double back = l < .0031308 ? l*12.92 : 1.055*pow(l, 1/2.4)-.055;
        CHECK(std::abs(back-value) < 1e-6);
    }
}
}
int main() {
    game::Load();
    Settings();
    Views();
    Buffers(false);
    Buffers(true);
    Buffers(false,{1920,1200});
    Buffers(true,{2520,1080});
    Filter();
    NativeResolve();
    ResolutionChange();
    Mirrors();
    puts("supersampling: settings, guards, fallback, view, controller, footprint and extended sRGB passed");
}
