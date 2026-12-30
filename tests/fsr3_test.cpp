// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Exercise the consumer contract without a graphics device.
#include "game_image.h"
#include "../src/render/scene_targets.cpp"
#include "../src/render/fsr3.cpp"

namespace ub {
Module* Registered(const char*) { return nullptr; }
void RegisterEffect(const EffectHooks&) {}
}

namespace {
// A resolve exchanges the texture wrappers between the two size changes.
// The saved level must follow the write side even after an odd swap count.
struct Mock {
    void** methods;
    unsigned refs;
    Mock* level;
};
ULONG WINAPI Drop(Mock* m) {
    CHECK(m->refs);
    return --m->refs;
}
HRESULT WINAPI Level(Mock* m, UINT index, IDirect3DSurface9** result) {
    CHECK(!index && m->refs && m->level);
    ++m->level->refs;
    *result = reinterpret_cast<IDirect3DSurface9*>(m->level);
    return S_OK;
}
void PingPong() {
    using namespace supersampling;
    void* methods[19]{};
    methods[2] = reinterpret_cast<void*>(Drop);
    methods[18] = reinterpret_cast<void*>(Level);
    Mock levels[4]{}, textures[4]{};
    for (unsigned i=0; i<4; ++i) {
        levels[i] = {methods,0,nullptr};
        textures[i] = {methods,1,&levels[i]};
    }
    auto tex = [&](int i) { return reinterpret_cast<IDirect3DTexture9*>(&textures[i]); };
    Texture a{}, b{};
    a.object = tex(0);
    b.object = tex(1);
    Surface surface{};
    surface.read = &a;
    surface.write = &b;
    fsr31::Scene view;
    view.reduced.reset(new Replacement{nullptr});
    auto& r = *view.reduced;
    *r.textures.Add(&a.object) = tex(2);
    *r.textures.Add(&b.object) = tex(3);
    Level(&textures[1],0,&surface.level);
    Level(&textures[3],0,r.surfaces.Add(&surface.level));
    view.SwapTargets();
    CHECK(surface.level==reinterpret_cast<IDirect3DSurface9*>(&levels[3]));
    std::swap(surface.read,surface.write);
    surface.level->Release();
    Level(&textures[2],0,&surface.level);
    view.SwapTargets();
    CHECK(surface.level==reinterpret_cast<IDirect3DSurface9*>(&levels[0]));
    CHECK(!levels[1].refs && !levels[3].refs);
    view.reduced.reset();
    CHECK(!levels[2].refs && !textures[2].refs && !textures[3].refs);
    surface.level->Release();
    a.object->Release();
    b.object->Release();
    CHECK(!levels[0].refs && !textures[0].refs && !textures[1].refs);
}

struct Renderer : IUbFsr {
    unsigned released = 0, frames = 0;
    HRESULT result = S_OK;
    UbFsrFrame last;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { ++released; return 0; }
    HRESULT STDMETHODCALLTYPE GetInfo(UbFsrInfo*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Resolve(const UbFsrFrame* f) override {
        ++frames;
        last = *f;
        return result;
    }
};

void Contract() {
    using namespace fsr31;
    CHECK(Early() && !ub::temporalResolve && !ub::temporalOutputSize);
    CHECK(Scale(100)==10000 && Scale(-1)==10000 && Scale(73.1f)==7310 && Scale(50)==5000);
    using ub::Smoothing;
    CHECK(ub::CanSmooth(Smoothing::Off,nullptr) && ub::CanSmooth(Smoothing::Smaa,nullptr));
    for (auto m : {Smoothing::Fsr31,Smoothing::Fsr4,Smoothing::Dlss,Smoothing::Xess})
        CHECK(!ub::CanSmooth(m,nullptr));
    CHECK(SingleSample());
    Global<unsigned char>(0x18B8627) ^= 1;
    CHECK(!SingleSample());
    Global<unsigned char>(0x18B8627) ^= 1;
    Reset();
    Renderer renderer;
    api = &renderer;
    auto device = reinterpret_cast<IDirect3DDevice9*>(&renderer);
    Global<IDirect3DDevice9*>(0x2079CCC) = device;
    mode = 1;
    info.width = info.outputWidth = 2560;
    info.height = info.outputHeight = 1440;
    unsigned x, y;
    OutputSize(2560,1440,x,y);
    CHECK(x==2560 && y==1440);
    OutputSize(1706,960,x,y);
    CHECK(!x && !y);
    mode = 2;
    info.width = 1706;
    info.height = 960;
    OutputSize(1706,960,x,y);
    CHECK(!x && !y); // no associated main view
    scene.renderer = &renderer;
    OutputSize(1706,960,x,y);
    CHECK(x==2560 && y==1440);
    scene.renderer = nullptr;

    mode = 1;
    ub::TemporalInputs t;
    t.device = device;
    t.version = 2;
    CHECK(!Resolve(t));
    t.version = 1;
    t.bytes--;
    CHECK(!Resolve(t) && !renderer.frames);
    t.bytes++;
    t.renderWidth = t.outputWidth = 2560;
    t.renderHeight = t.outputHeight = 1440;
    t.jitterX = .25f;
    t.jitterY = -.375f;
    t.nearPlane = 10;
    t.verticalFov = 1.2f;
    t.elapsedMs = 1.5f;
    t.reset = 0;
    t.reactive = t.composition = reinterpret_cast<IDirect3DTexture9*>(&renderer);
    ub::Shared().presents = 42;
    CHECK(Resolve(t) && renderer.frames==1 && ub::temporalResolvedPresent==42);
    const auto& f = renderer.last;
    CHECK(f.width==2560 && f.height==1440 && f.outputWidth==2560 && f.outputHeight==1440);
    CHECK(f.jitterX==.25f && f.jitterY==-.375f && f.nearPlane==10 && f.fovY==1.2f);
    CHECK(f.elapsedMs==1.5f && !f.reset && f.reactive==t.reactive && f.composition==t.composition);

    ub::Shared().presents = 43;
    renderer.result = E_FAIL;
    CHECK(!Resolve(t) && refused && ub::temporalResolvedPresent!=43);
    CHECK(!Resolve(t) && renderer.frames==2);
    Reset();
    CHECK(!refused && !api && renderer.released==1 && ub::temporalResolvedPresent==~0u);
    Reset();
    CHECK(renderer.released==1);
}
}
int main() {
    game::Load();
    PingPong();
    Contract();
    puts("FSR consumer: ping-pong, output sizes, ABI, forwarding, fallback and reset passed");
}
