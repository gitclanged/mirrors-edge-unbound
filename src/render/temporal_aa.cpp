// Main world only. Diagnostics remain opt-in in development builds.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace temporal {
using Matrix = std::array<float,16>;
struct Offset { float x,y; };
struct Camera {
    Matrix p, v;
    std::array<float,3> eye;
    unsigned w, h, generation;
    uintptr_t scene, pawn, state;
    float time;
};

Offset Sample(unsigned index, bool grid, unsigned phases=0) {
    index %= grid || !phases ? 16 : phases;
    if (grid) return {float(index%4)*.25f-.375f,float(index/4)*.25f-.375f};
    auto inverse = [](unsigned n, unsigned base) {
        float value = 0, scale = 1;
        for (; n; n /= base) { scale /= base; value += scale * (n%base); }
        return value - .5f;
    };
    // The SDK uses the unmodified Halton(2,3) cycle. Retain the centred
    // diagnostic sequence for the standalone history comparisons.
    if (phases) return {inverse(index+1,2),inverse(index+1,3)};
    // Centre the finite cycle. Its uncorrected centroid is (-15/512,-1/27).
    return {inverse(index+1,2)+15.f/512,inverse(index+1,3)+1.f/27};
}

bool Perspective(const Matrix& p) {
    for (float f : p) if (!std::isfinite(f)) return false;
    // 583880 uses 0.999 for an infinite far plane with room above it.
    return p[0] > 0 && p[5] > 0 && p[10] >= .999f && p[14] < 0 && p[11] == 1 &&
        !p[1] && !p[2] && !p[3] && !p[4] && !p[6] && !p[7] && !p[12] && !p[13] && !p[15];
}

// Row vectors. Right and down are positive pixel shifts. Shift clip XY by
// a multiple of W, leaving Z and W (and hence the device depth) untouched.
Matrix Shift(Matrix vp, Offset j, unsigned w, unsigned h) {
    for (int i = 0; i < 16; i += 4) {
        vp[i]   += vp[i+3] * (2*j.x / w);
        vp[i+1] -= vp[i+3] * (2*j.y / h);
    }
    return vp;
}

Matrix ShiftInverse(Matrix inverse, Offset j, unsigned w, unsigned h) {
    // (VP * J)^-1 = J^-1 * (VP)^-1. This keeps screen-to-world lookups
    // aligned with the raster without touching the projection used for culling.
    for (int i = 0; i < 4; ++i)
        inverse[12+i] -= inverse[i]*(2*j.x/w) - inverse[4+i]*(2*j.y/h);
    return inverse;
}

bool Continuous(const Camera& cur, const Camera& old) {
    if (!old.w || cur.w != old.w || cur.h != old.h || cur.state != old.state ||
        cur.scene != old.scene || cur.pawn != old.pawn || cur.generation != old.generation ||
        !(cur.time >= old.time && cur.time-old.time < .25f)) return false;
    for (int i : {0,5}) if (!(std::abs(cur.p[i]/old.p[i]-1) < .15f)) return false;
    float delta = 0;
    for (int axis = 0; axis < 3; ++axis) {
        float cosine = 0;
        for (int i = axis; i < 12; i += 4) cosine += cur.v[i]*old.v[i];
        if (!(cosine > .8f)) return false;
        float d = cur.eye[axis]-old.eye[axis];
        delta += d*d;
    }
    return delta < 300*300;
}

// Project (ndcX, ndcY, 1, 1/viewZ) directly into previous clip X,Y,W.
// Difference the camera origins first, avoiding a large float world
// position and a nearly cancelling translation at every pixel.
std::array<float,12> Transform(const Camera& cur, const Camera& old) {
    std::array<float,12> m{};
    for (int out = 0; out < 3; ++out) {
        for (int axis = 0; axis < 3; ++axis) {
            int i = axis*4;
            double x = double(cur.v[i])/cur.p[0], y = double(cur.v[i+1])/cur.p[5];
            double z = cur.v[i+2] - x*cur.p[8] - y*cur.p[9];
            double b = old.v[i+2];
            if (out != 2) b = old.v[i+out]*double(old.p[5*out]) + b*old.p[8+out];
            m[4*out]   += float(b*x);
            m[4*out+1] += float(b*y);
            m[4*out+2] += float(b*z);
            m[4*out+3] += float(b*(cur.eye[axis]-old.eye[axis]));
        }
    }
    return m;
}
} // namespace temporal

#ifndef TEMPORAL_TEST
#include "../core/paths.h"
#include "../core/script.h"
#include "effects.h"
#include "temporal_inputs.h"
#include "smoothing.h"
#include "shaders/temporal_vectors.h"
#include "shaders/temporal_history.h"
#include "shaders/temporal_mesh.h"
#include "shaders/temporal_mesh_vs.h"
#include "shaders/temporal_skin_vs.h"
#include "shaders/temporal_reactive.h"
#include <cstdio>
#include <intrin.h>
namespace temporal {
using ub::At;
using ub::Global;

int mode;
void* playerClass;
ub::Module* photo;
ub::paths::Path output;
float captureTime;
bool captured, flyby, exact, trace;
using Constructor = void*(__thiscall*)(void*,void*,void*,void*,int,int);
using InitFn = void(__thiscall*)(void*);
using PostFn = unsigned(__thiscall*)(void*,unsigned,unsigned);
Constructor construct;
InitFn init;

struct Ticket {
    std::atomic<void*> renderer{};
    void* view;
    uintptr_t pawn;
    unsigned generation;
} tickets[8];

// Only on the game thread. Never chase game objects from the render thread.
uintptr_t Player(void* family) {
    auto w = Global<void*>(0x1FFBCA4);
    auto engine = Global<void*>(0x1FF8B20);
    // In-game cinematics and free cameras still have a single main view.
    // Allow a stationary world clock. Only accept the actual game scene.
    if (!playerClass || !w || !engine || At<int>(engine,0x2C0) != 1 ||
        !At<void*>(w,0x40) || At<void*>(family,0x10) != At<void*>(w,0x40) ||
        At<int>(family,4) != 1 || At<int>(family,0x38) != 1 || !(At<float>(family,0x20)>=0) ||
        (At<unsigned>(family,0x14)&0x801000) != 0x1000 || (At<unsigned>(family,0x18)&0x80000) ||
        Global<int>(0x1FFB250) || Global<int>(0x1FFBCA8) || (At<unsigned>(engine,0x454)&1)) return 0;
    auto players = At<void**>(engine,0x2BC);
    auto pc = players && *players ? At<void*>(*players,0x40) : nullptr;
    if (!pc || (At<unsigned>(pc,0x2EC)&0x80000)) return 0;
    bool locked = (At<unsigned>(pc,0x2EC)&0x4000) || At<unsigned char>(pc,0x2FD);
    if (locked && !flyby && !ub::temporalResolve) return 0;
    auto pawn = At<void*>(pc,0x1C0);
    if (pawn && (!ub::IsA(pawn,playerClass) || At<int>(pawn,0x2B8) <= 0)) return 0;
    if (!pawn && !(locked && ub::temporalResolve)) return 0;
    auto level = At<void*>(w,0x50);
    auto actors = level && At<int>(level,0x40)>0 ? At<void**>(level,0x3C) : nullptr;
    auto info = actors ? *actors : nullptr;
    if (!info || (At<unsigned>(info,0x1D0)&0x182300) != 0x200 ||
        (At<void*>(info,0xC54) && !ub::temporalResolve) ||
        !(At<float>(info,0xC34) >= (flyby ? 8.5f : 1.f))) return 0;
    int count = At<int>(info,0xBF0);
    auto parts = At<void**>(info,0xBEC);
    if (count < 0 || count > At<int>(info,0xBF4) || (count && !parts)) return 0;
    for (int i = 0; i < count; ++i) if (parts[i]) {
        unsigned f = At<unsigned>(parts[i],0x60);
        if (((f&0x180) && !At<void*>(parts[i],0x44)) || (f&0x101)==0x100) return 0;
    }
    return uintptr_t(pawn ? pawn : pc);
}

void* __fastcall Construct(void* renderer, void*, void* family, void* proxy, void* matrix, int a, int b) {
    auto result = construct(renderer,family,proxy,matrix,a,b);
    if (uintptr_t(_ReturnAddress()) != 0xCE8226 || result != renderer) return result;
    static unsigned generation;
    uintptr_t pawn = Player(family);
    if (trace) {
        static uintptr_t active;
        if (active!=pawn) {
            active=pawn;
            ub::Log("Temporal: player %08X photo %d",unsigned(active),photo && photo->postTick);
        }
    }
    auto view = At<void*>(renderer,0x44);
    if (pawn && view && !a && !b && At<int>(renderer,0x48)==1 && At<void*>(view,4)) {
        for (auto& t : tickets) if (!t.renderer.load(std::memory_order_acquire)) {
            t.view = view;
            t.pawn = pawn;
            t.generation = generation;
            t.renderer.store(renderer,std::memory_order_release);
            return result;
        }
    }
    ++generation;
    return result;
}

struct Frame {
    Camera camera;
    Offset jitter;
    unsigned index, present;
    bool valid;
    double time;
};
Frame previous;
struct Draw {
    Frame frame;
    void* renderer;
    void* view;
    Matrix original, inverse;
    IDirect3DDevice9* dev;
    bool vectors;
} draw;

ub::RenderTarget motion, depth, history[2], first;
ub::RenderTarget mask, resolved, cameraOnly, priorDepth, reject, color[2];
bool suspended;
IDirect3DPixelShader9 *vectorsPS, *historyPS, *reactivePS;
IDirect3DDevice9 *vectorsDevice, *historyDevice, *reactiveDevice;
} // namespace temporal
#include "temporal_objects.h"
namespace temporal {

void Reset() {
    if (trace) ub::Log("Temporal: device resources released");
    objects::Reset();
    draw = {};
    previous = {};
    suspended = false;
    for (auto t : {&motion,&depth,&priorDepth,&mask,&resolved,&cameraOnly,&history[0],&history[1],&first}) t->Release();
    for (auto t : {&reject,&color[0],&color[1]}) t->Release();
    if (vectorsPS) vectorsPS->Release();
    if (historyPS) historyPS->Release();
    if (reactivePS) reactivePS->Release();
    vectorsPS = historyPS = reactivePS = nullptr;
    vectorsDevice = historyDevice = reactiveDevice = nullptr;
}

constexpr D3DFORMAT linear = D3DFMT_A16B16G16R16F;
constexpr D3DFORMAT intz = D3DFORMAT(MAKEFOURCC('I','N','T','Z'));
IDirect3DSurface9* SceneDepth() {
    auto handle = Global<char*>(0x1FFCC80);
    return handle ? *reinterpret_cast<IDirect3DSurface9**>(handle-4) : nullptr;
}
bool Prepare(IDirect3DDevice9* d, const Camera& c) {
    if (suspended) return false;
    unsigned w=c.w, h=c.h;
    if (ub::temporalOutputSize) ub::temporalOutputSize(c.w,c.h,w,h);
    if (!w || !h) return false;
    auto surface = SceneDepth();
    D3DSURFACE_DESC desc{};
    if (!d || !surface || FAILED(surface->GetDesc(&desc)) || desc.Format != intz ||
        desc.MultiSampleType != D3DMULTISAMPLE_NONE || desc.Width != c.w || desc.Height != c.h) {
        ub::EffectNote("Temporal: need single sample INTZ at render size, format %X %dx%d",
                       int(desc.Format),int(desc.Width),int(desc.Height));
        return false;
    }
    auto failure = [] {
        if (ub::temporalFailure) ub::temporalFailure("temporal allocation failed");
        return false;
    };
    if (motion.owner != d || motion.w != c.w || motion.h != c.h) {
        MEMORYSTATUSEX memory{sizeof memory};
        if (!GlobalMemoryStatusEx(&memory) || memory.ullAvailVirtual < (1ull<<30)) return failure();
    }
    if (!ub::EnsurePixelShader(d,vectorsDevice,vectorsPS,(const DWORD*)g_sh_temporal_vectors) ||
        !motion.Ensure(d,c.w,c.h,D3DFMT_G16R16F) || !depth.Ensure(d,c.w,c.h,D3DFMT_R32F) ||
        !priorDepth.Ensure(d,c.w,c.h,D3DFMT_R32F) || !mask.Ensure(d,c.w,c.h,D3DFMT_L8) ||
        !ub::EnsurePixelShader(d,reactiveDevice,reactivePS,(const DWORD*)g_sh_temporal_reactive) ||
        !reject.Ensure(d,c.w,c.h,D3DFMT_L8) || !color[0].Ensure(d,c.w,c.h,D3DFMT_L8) ||
        !color[1].Ensure(d,c.w,c.h,D3DFMT_L8)) return failure();
    if (ub::temporalResolve && !resolved.Ensure(d,w,h,linear)) return failure();
    if (!objects::Prepare(d)) return failure();
    if (mode == 1) return true;
    return ub::EnsurePixelShader(d,historyDevice,historyPS,(const DWORD*)g_sh_temporal_history) &&
        history[0].Ensure(d,c.w,c.h,linear) && history[1].Ensure(d,c.w,c.h,linear) &&
        (!*output || (first.Ensure(d,c.w,c.h,linear) && cameraOnly.Ensure(d,c.w,c.h,D3DFMT_G16R16F)));
}

// Ensure +110 really is V*P. Reject oblique and nonstandard views.
bool MatchesProjection(const Camera& c, const Matrix& vp) {
    for (int i=0; i<16; ++i) {
        float expected = 0;
        for (int k=0; k<4; ++k) expected += c.v[(i&12)+k]*c.p[k*4+(i&3)];
        if (!(std::abs(vp[i]-expected) < (i<12 ? .0001f : .1f))) return false;
    }
    for (float e : c.eye) if (!std::isfinite(e)) return false;
    return true;
}

void __fastcall Views(void* renderer, void*) {
    init(renderer);
    void* v = At<void*>(renderer,0x44);
    Camera c{};
    for (auto& t : tickets) if (t.renderer.load(std::memory_order_acquire) == renderer) {
        if (v == t.view) { c.pawn = t.pawn; c.generation = t.generation; }
        t.renderer.store(nullptr,std::memory_order_release);
        break;
    }
    if (!c.pawn || !v || renderer == ub::enlargedMirrorRenderer) return;
    if ((!ub::fsrActive && Global<int>(0x1FFA8BC)>1) || At<int>(renderer,0x100) || At<int>(renderer,0x104) ||
        At<int>(v,0x34) || At<int>(v,0x38) || At<int>(renderer,0x48)!=1) {
        previous = {};
        ub::EffectNote("Temporal: skipped MSAA or unsupported rectangle");
        return;
    }
    c.scene = At<uintptr_t>(renderer,0);
    c.state = At<uintptr_t>(v,4);
    c.time = At<float>(renderer,0x20);
    c.w = At<unsigned>(v,0x3C);
    c.h = At<unsigned>(v,0x40);
    c.v = At<Matrix>(v,0x50);
    c.p = At<Matrix>(v,0x90);
    c.eye = At<std::array<float,3>>(v,0x1D0);
    auto& vp = At<Matrix>(v,0x110);
    auto d = Global<IDirect3DDevice9*>(0x2079CCC);
    static bool reported;
    if (trace && !reported) {
        reported = true;
        ub::Log("Temporal: world %ux%u P %.7g %.7g %.7g %.7g %.9g %.9g VP match %d velocity enabled %d requested %d",
            c.w,c.h,c.p[0],c.p[5],c.p[8],c.p[9],c.p[10],c.p[14],MatchesProjection(c,vp),
            Global<int>(0x1FFA8AC),At<int>(v,0x668));
        // Same order, group and pre-translucency flag as CD9E30..CD9E8B.
        auto proxies = At<void**>(v,0x720);
        int count = At<int>(v,0x724);
        for (int i=0; proxies && i<count && count<=64; ++i) if (auto p = proxies[i]) {
            unsigned flags = At<unsigned>(p,4);
            ub::Log("Temporal: effect %d group %u pre %u render %08X",i,flags&7,(flags>>4)&1,
                    unsigned(ub::VT(p,4)));
        }
    }
    if (!Perspective(c.p) || !MatchesProjection(c,vp) || c.w<100 || c.h<100 ||
        c.w != Global<unsigned>(0x1FFCC1C) || c.h != Global<unsigned>(0x1FFCC20) || !Prepare(d,c)) {
        previous = {};
        ub::EffectNote("Temporal: unsupported projection, size or device");
        return;
    }
    unsigned present = ub::Shared().presents;
    bool valid = previous.camera.w != 0 && Continuous(c,previous.camera) && present-previous.present==1 &&
                 !At<unsigned>(v,0x670);
    unsigned index = valid ? previous.index+1 : 0;
    Offset offset = mode==4 ? Offset{} : Sample(index,mode==3,ub::temporalResolve ? ub::temporalPhases : 0);
    if (trace && (index<2 || c.p[0]!=previous.camera.p[0]))
        ub::Log("Temporal: history %u present %u scene %08X pawn %08X t %.3f projection %.4g",
            index,present,unsigned(c.scene),unsigned(c.pawn),c.time,c.p[0]);
    auto& inverse = At<Matrix>(v,0x190);
    draw = {{c,offset,index,present,valid,ub::Now()},renderer,v,vp,inverse,d,false};
    objects::Begin(valid);
    vp = Shift(vp,offset,c.w,c.h);
    inverse = ShiftInverse(inverse,offset,c.w,c.h);
}

bool WantDepth() { return draw.view != nullptr; }
bool Render(unsigned group) {
    auto d = draw.dev;
    const auto& f = draw.frame;
    const auto& c = f.camera;
    // No RESZ fallback and no dependency on which depth surface the
    // previous effect left bound. The scene owns this INTZ surface.
    auto surface = SceneDepth();
    IDirect3DTexture9* z = nullptr;
    if (!surface || FAILED(surface->GetContainer(__uuidof(IDirect3DTexture9),(void**)&z)) || !z) return false;
    z->Release(); // borrowed below while the scene owns its level
    auto m = Transform(c,f.valid ? previous.camera : c);
    float constants[] = {2.f/c.w,-2.f/c.h,f.jitter.x,f.jitter.y,c.p[10],1.f/c.p[14],.5f*c.w,-.5f*c.h,
        previous.jitter.x-f.jitter.x,previous.jitter.y-f.jitter.y,
        f.valid ? -previous.camera.p[14]/previous.camera.p[10] : 0.f,0};
    ub::DeviceStateGuard guard;
    guard.Begin(d,2,2,6);
    IDirect3DSurface9* other = nullptr;
    for (unsigned i : {1u,2u})
        if (SUCCEEDED(d->GetRenderTarget(i,&other)) && other) { other->Release(); return false; }
    if (FAILED(d->SetRenderTarget(0,motion.surf)) || FAILED(d->SetRenderTarget(1,depth.surf))) return false;
    if (FAILED(d->SetRenderTarget(2,reject.surf))) { d->SetRenderTarget(1,nullptr); return false; }
    ub::SetSampler(d,0,z,false);
    ub::SetSampler(d,1,f.valid ? priorDepth.tex : z,false);
    bool ok = group!=1 || (SUCCEEDED(d->SetPixelShaderConstantF(0,m.data(),3)) &&
                   SUCCEEDED(d->SetPixelShaderConstantF(3,constants,3)) &&
                   ub::DrawFullscreen(d,c.w,c.h,0,0,1,1,vectorsPS));
    if (ok && group==1 && *output && !captured && (exact || f.index%16==15) && c.time>=captureTime)
        ok = SUCCEEDED(d->StretchRect(motion.surf,nullptr,cameraOnly.surf,nullptr,D3DTEXF_NONE));
    if (ok) ok = objects::Replay(d);
    d->SetRenderTarget(2,nullptr);
    d->SetRenderTarget(1,nullptr);
    return ok;
}
bool World(const ub::ViewContext& ctx) {
    if (ctx.view == draw.view && ctx.dev == draw.dev && !ctx.isMSAA) draw.vectors=Render(1);
    return false;
}
unsigned __fastcall Group(void* renderer, void*, unsigned group, unsigned pre) {
    if (renderer==draw.renderer && draw.vectors && group>1 && objects::Pending())
        draw.vectors=Render(group);
    return ((PostFn)0xCD9DD0)(renderer,group,pre);
}

// Explicit diagnostic snapshots only. Finish the pair before any readback.
// No transfers to host memory during the timing runs.
bool WriteSurface(FILE* file, IDirect3DSurface9* source, unsigned stride) {
    auto d = draw.dev;
    D3DSURFACE_DESC desc{};
    IDirect3DSurface9* copy = nullptr;
    if (FAILED(source->GetDesc(&desc)) || FAILED(d->CreateOffscreenPlainSurface(
            desc.Width,desc.Height,desc.Format,D3DPOOL_SYSTEMMEM,&copy,nullptr))) return false;
    D3DLOCKED_RECT lock{};
    bool ok = SUCCEEDED(d->GetRenderTargetData(source,copy)) &&
              SUCCEEDED(copy->LockRect(&lock,nullptr,D3DLOCK_READONLY));
    if (ok) {
        auto row = static_cast<const char*>(lock.pBits);
        for (unsigned y=0; y<desc.Height && ok; ++y, row+=lock.Pitch)
            ok = fwrite(row,stride,desc.Width,file)==desc.Width;
        copy->UnlockRect();
    }
    copy->Release();
    return ok;
}

void Snapshot(IDirect3DSurface9* current, const ub::RenderTarget& accumulated) {
    captured = true;
    auto& f = draw.frame;
    const auto& c = f.camera;
    auto file = _wfopen(output,L"wb");
    bool ok = false;
    if (file) {
        unsigned header[] = {c.w,c.h,f.index,f.present};
        float data[] = {previous.jitter.x,previous.jitter.y,f.jitter.x,f.jitter.y,previous.camera.time,c.time};
        ok = fwrite(header,sizeof header,1,file) && fwrite(data,sizeof data,1,file);
        for (const Camera* camera : {&previous.camera,&f.camera}) {
            ok = ok && fwrite(camera->p.data(),sizeof(float),16,file)==16 &&
                 fwrite(camera->v.data(),sizeof(float),16,file)==16 &&
                 fwrite(camera->eye.data(),sizeof(float),3,file)==3;
        }
        ok = ok && WriteSurface(file,first.surf,8) && WriteSurface(file,current,8) &&
             WriteSurface(file,motion.surf,4) && WriteSurface(file,depth.surf,4) &&
             WriteSurface(file,accumulated.surf,8) && WriteSurface(file,mask.surf,1) &&
             WriteSurface(file,cameraOnly.surf,4);
        if (fclose(file)) ok = false;
    }
    ub::Log("Temporal: snapshot %s at %.5f -> %.5f (%u)",ok ? "complete" : "failed",previous.camera.time,c.time,f.index);
}

bool Resolve(IDirect3DTexture9* scene) {
    if (!ub::temporalResolve) return true;
    const auto& f = draw.frame;
    const auto& c = f.camera;
    ub::TemporalInputs args;
    args.device = draw.dev;
    args.sceneColor = scene;
    args.depth = depth.tex;
    args.motion = motion.tex;
    args.reactive = args.composition = mask.tex;
    args.output = resolved.tex;
    args.renderWidth = c.w;
    args.renderHeight = c.h;
    args.outputWidth = resolved.w;
    args.outputHeight = resolved.h;
    args.jitterX = f.jitter.x;
    args.jitterY = f.jitter.y;
    args.verticalFov = 2*std::atan(1.f/c.p[5]);
    args.nearPlane = -c.p[14]/c.p[10];
    args.elapsedMs = f.valid ? float(1000*(f.time-previous.time)) : 0;
    args.reset = !f.valid || objects::rejectAll;
    bool ok = ub::temporalResolve(args);
    if (ok && c.w==resolved.w && c.h==resolved.h) {
        IDirect3DSurface9* target = nullptr;
        ok = SUCCEEDED(scene->GetSurfaceLevel(0,&target)) &&
             SUCCEEDED(draw.dev->StretchRect(resolved.surf,nullptr,target,nullptr,D3DTEXF_NONE));
        if (target) target->Release();
    }
    if (!ok) {
        suspended = true;
        ub::temporalResolvedPresent = ~0u;
        if (ub::temporalFailure) ub::temporalFailure("resolve failed");
    }
    return ok;
}

// Fourth texture for the R8 mask. Leave the shared effect
// guard and its three-sampler cost unchanged for the other modules.
struct MaskSampler {
    IDirect3DDevice9* d;
    IDirect3DBaseTexture9* texture = nullptr;
    DWORD states[3]{}, srgb{};
    MaskSampler(IDirect3DDevice9* device, IDirect3DTexture9* input) : d(device) {
        d->GetTexture(3,&texture);
        d->GetSamplerState(3,D3DSAMP_SRGBTEXTURE,&srgb);
        d->SetSamplerState(3,D3DSAMP_SRGBTEXTURE,FALSE);
        for (unsigned i=0;i<3;++i) {
            auto type = D3DSAMPLERSTATETYPE(D3DSAMP_MAGFILTER+i);
            d->GetSamplerState(3,type,&states[i]);
            d->SetSamplerState(3,type,i==2 ? D3DTEXF_NONE : D3DTEXF_POINT);
        }
        d->SetTexture(3,input);
    }
    ~MaskSampler() {
        d->SetTexture(3,texture);
        d->SetSamplerState(3,D3DSAMP_SRGBTEXTURE,srgb);
        if (texture) texture->Release();
        for (unsigned i=0;i<3;++i)
            d->SetSamplerState(3,D3DSAMPLERSTATETYPE(D3DSAMP_MAGFILTER+i),states[i]);
    }
};

bool Reactive(IDirect3DTexture9* scene) {
    auto d = draw.dev;
    const auto& f = draw.frame;
    const auto& c = f.camera;
    ub::DeviceStateGuard guard;
    guard.Begin(d,3,2,2);
    IDirect3DSurface9* other = nullptr;
    if (SUCCEEDED(d->GetRenderTarget(1,&other)) && other) { other->Release(); return false; }
    if (FAILED(d->SetRenderTarget(0,color[f.index%2].surf)) || FAILED(d->SetRenderTarget(1,mask.surf))) return false;
    ub::SetSampler(d,0,scene,false);
    ub::SetSampler(d,1,motion.tex,false);
    ub::SetSampler(d,2,f.valid ? color[previous.index%2].tex : scene,true);
    MaskSampler sampler(d,reject.tex);
    float params[] = {1.f/c.w,1.f/c.h,previous.jitter.x-f.jitter.x,previous.jitter.y-f.jitter.y,
                      objects::rejectAll ? 1.f : 0.f,0,0,0};
    bool ok = SUCCEEDED(d->SetPixelShaderConstantF(0,params,2)) &&
              ub::DrawFullscreen(d,c.w,c.h,0,0,1,1,reactivePS);
    d->SetRenderTarget(1,nullptr);
    return ok;
}

bool Accumulate(IDirect3DTexture9* scene) {
    auto d = draw.dev;
    const auto& f = draw.frame;
    const auto& c = f.camera;
    auto& next = history[f.index%2];
    {
        ub::DeviceStateGuard guard;
        guard.Begin(d,3,2,1);
        if (FAILED(d->SetRenderTarget(0,next.surf))) return false;
        ub::SetSampler(d,0,scene,false);
        ub::SetSampler(d,1,motion.tex,false);
        ub::SetSampler(d,2,f.valid ? history[previous.index%2].tex : scene,true);
        MaskSampler sampler(d,mask.tex);
        float params[] = {1.f/c.w,1.f/c.h,1.f/(1+f.index%16),0};
        if (FAILED(d->SetPixelShaderConstantF(0,params,1)) ||
            !ub::DrawFullscreen(d,c.w,c.h,0,0,1,1,historyPS)) return false;
    }
    if (*output && !captured && (exact || f.index%16 >= 14)) {
        IDirect3DSurface9* surface = nullptr;
        if (FAILED(scene->GetSurfaceLevel(0,&surface))) return false;
        bool ok = true;
        if (exact ? !f.valid || c.time<captureTime : f.index%16 == 14)
            ok = SUCCEEDED(d->StretchRect(surface,nullptr,first.surf,nullptr,D3DTEXF_NONE));
        else if (f.valid && c.time >= captureTime) Snapshot(surface,next);
        surface->Release();
        if (!ok) return false;
    }
    return true;
}

unsigned __fastcall Post(void* renderer, void*, unsigned group, unsigned pre) {
    if (renderer == draw.renderer && draw.view) {
        At<Matrix>(draw.view,0x110) = draw.original;
        At<Matrix>(draw.view,0x190) = draw.inverse;
        auto handle = Global<char*>(0x1FFCC58);
        auto scene = handle ? *reinterpret_cast<IDirect3DTexture9**>(handle-4) : nullptr;
        D3DSURFACE_DESC desc{};
        bool ok = group==5 && !pre && scene && SUCCEEDED(scene->GetLevelDesc(0,&desc)) &&
                  desc.Format==linear && desc.Width==draw.frame.camera.w && desc.Height==draw.frame.camera.h &&
                  draw.vectors && Reactive(scene) && (mode==1 || Accumulate(scene)) && Resolve(scene);
        if (!ok) ub::EffectNote("Temporal: frame rejected, motion or colour unavailable");
        else if (objects::rejectAll) ub::EffectNote("Temporal: section list or pose invalid, full rejection");
        else if (draw.frame.valid) ub::EffectNote("Temporal: valid pair, %dx%d mode %d",
            int(draw.frame.camera.w),int(draw.frame.camera.h),mode);
        previous = ok ? draw.frame : Frame{};
        if (ok) std::swap(depth,priorDepth);
        objects::Finish(ok);
        draw = {};
    }
    return ((PostFn)0xCD9DD0)(renderer,group,pre);
}

bool Early() {
    mode = ub::temporalResolve ? 1 : 0;
#ifndef UB_RELEASE
    if (!mode) mode = ub::CfgInt("Harness","Temporal",0);
#endif
    if (mode<1 || mode>4) return true;
    auto effects = ub::Registered("GraphicsEffects");
    if (!effects || !effects->on || !ub::CfgBool("Graphics","ReadableDepth",true) ||
        memcmp((void*)0xCE8221,"\xE8\x8A\xF8\xFF\xFF",5) ||
        memcmp((void*)0xCE5629,"\x8D\x86\x10\x01\x00\x00",6)) {
        ub::Log("SKIP Temporal: need GraphicsEffects, readable depth and original view route");
        return false;
    }
    if (!objects::Install() ||
        !ub::PatchCall(0xCE7598,0xCD9DD0,(void*)Group,"Temporal foreground depth groups") ||
        !ub::PatchCall(0xCE7614,0xCD9DD0,(void*)Post,"Temporal before post effects") ||
        !ub::HookFn(0xCE32F0,(void*)Views,(void**)&init,"\x55\x8B\xEC\x83\xE4\xF0",6,"Temporal after visibility") ||
        !ub::HookFn(0xCE7AB0,(void*)Construct,(void**)&construct,"\x55\x8B\xEC\x83\xE4\xF0",6,"Temporal main view")) return false;
    ub::EffectHooks hooks{};
    hooks.wantPreFog = WantDepth;
    hooks.onPreFog = World;
    hooks.onReset = Reset;
    ub::RegisterEffect(hooks);
    return true;
}

void Ready() {
    if (mode<1 || mode>4) return;
#ifndef UB_RELEASE
    flyby = ub::CfgBool("Harness","CheckFlyby",false);
    trace = ub::CfgBool("Harness","TemporalTrace",false);
    if (mode!=1) {
        ub::paths::Diagnostic(output,"TemporalDump");
        captureTime = ub::CfgFloat("Harness","TemporalAt",0);
        exact = mode==2 && ub::CfgBool("Harness","TemporalExact",false);
    }
#endif
    playerClass = ub::FindObject("Class","TdGame.TdPlayerPawn");
    photo = ub::Registered("Photo");
    if (!playerClass) ub::Log("SKIP Temporal: no player class");
    else if (trace) ub::Log("Temporal: diagnostic mode %d",mode);
}
} // namespace temporal
UB_MODULE(temporal_aa, "TemporalInputs", temporal::Early, temporal::Ready, nullptr, nullptr);
#endif
