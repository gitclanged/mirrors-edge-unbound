#include "../core/core.h"
#include "effects.h"
#include "smoothing.h"
#include <cstdio>
#include "scene_targets.h"
#include "temporal_inputs.h"
#include <memory>
#include <cstring>

namespace fsr31 {
using ub::At;
using ub::Global;
using supersampling::Size;
using supersampling::Replacement;
using PostFn = unsigned(__thiscall*)(void*, unsigned, unsigned);
PostFn originalPost;
int mode;
int helperMethod, helperScale;
const char* MethodName() {
    return helperMethod==4 ? "FSR 4" : helperMethod==5 ? "DLSS" : helperMethod==6 ? "XeSS" : "FSR 3.1";
}
IUbFsr* api;
UbFsrInfo info;
bool refused, announced, accepted;
#ifndef UB_RELEASE
bool forceFailure;
unsigned calls;
LONGLONG elapsed;
#endif

void Refuse(const char* why) {
    if (!refused) ub::Log("%s: %s, retaining spatial AA", MethodName(), why);
    refused = true;
}

bool Available(IDirect3DDevice9* d) {
    if (!d || refused) return false;
    if (api) return true;
#ifndef UB_RELEASE
    if (forceFailure) {
        Refuse("forced allocation failure");
        return false;
    }
#endif
    if (helperMethod) {
        IUbUpscale* pass = nullptr;
        if (FAILED(d->QueryInterface(__uuidof(IUbUpscale), reinterpret_cast<void**>(&pass))) ||
            !pass || FAILED(pass->Start(helperMethod,helperScale)) || FAILED(pass->GetInfo(&info))) {
            if (pass) pass->Release();
            Refuse("helper unavailable");
            return false;
        }
        api = pass;
        return true;
    }
    if (FAILED(d->QueryInterface(__uuidof(IUbFsr), reinterpret_cast<void**>(&api))) ||
        !api || FAILED(api->GetInfo(&info))) {
        Refuse("renderer unavailable");
        return false;
    }
    return true;
}

// The render thread borrows the smaller target set only between InitViews
// (after captures) and the group 5 boundary. No edits to the player camera.
struct Scene {
    void* renderer = nullptr;
    void* view = nullptr;
    std::unique_ptr<Replacement> reduced;
    float rectangle[4], uv[4];
    unsigned extent[2];
    Size size;
    void* targets = reinterpret_cast<void*>(supersampling::targets);

    void SwapTargets() {
        reduced->textures.Commit();
        reduced->surfaces.Commit();
        // A scene resolve can exchange the read and write texture wrappers
        // while this set is in use. The surface saved in the other set can
        // then refer to the read side. Reattach its current write level.
        auto& list = reduced->surfaces;
        for (unsigned i=0; i<list.count; ++i) {
            auto slot = list.entries[i].slot;
            using supersampling::Surface;
            auto target = reinterpret_cast<Surface*>(reinterpret_cast<char*>(slot)-offsetof(Surface,level));
            if (!target->write) continue;
            IDirect3DSurface9* level = nullptr;
            if (SUCCEEDED(target->write->object->GetSurfaceLevel(0,&level))) {
                (*slot)->Release();
                *slot = level;
            }
        }
    }

    void Restore() {
        if (!renderer) return;
        SwapTargets();
        supersampling::Dimensions(targets, {info.outputWidth,info.outputHeight});
        memcpy(&At<float>(view,0x24),rectangle,sizeof rectangle);
        memcpy(&At<float>(view,0x230),uv,sizeof uv);
        memcpy(&At<unsigned>(renderer,0xA0),extent,sizeof extent);
        At<Size>(view,0x3C) = size;
        renderer = view = nullptr;
    }

    bool Begin(void* r) {
        if (renderer || refused || !r || r==ub::enlargedMirrorRenderer ||
            At<int>(r,0x48)!=1 || At<int>(r,0x100) || At<int>(r,0x104) ||
            !At<int>(r,0x3C)) return false;
        auto v = At<void*>(r,0x44);
        if (!v || At<int>(v,0x34) || At<int>(v,0x38)) return false;
        auto d = Global<IDirect3DDevice9*>(0x2079CCC);
        if (!Available(d)) return false;
        Size full{info.outputWidth,info.outputHeight}, low{info.width,info.height};
        if (low==full || At<Size>(v,0x3C)!=full || At<Size>(targets,0x24)!=full) return false;
        if (!reduced) {
            MEMORYSTATUSEX m{sizeof m};
            auto pending = std::unique_ptr<Replacement>(new(std::nothrow) Replacement{d});
            if (!pending || !GlobalMemoryStatusEx(&m) || m.ullAvailVirtual < (1ull<<30) ||
                !pending->Prepare(targets,full,low) || !GlobalMemoryStatusEx(&m) || m.ullAvailVirtual < (1ull<<30)) {
                Refuse("scene allocation");
                return false;
            }
            reduced = std::move(pending);
        }
        size = full;
        renderer = r;
        view = v;
        memcpy(rectangle,&At<float>(v,0x24),sizeof rectangle);
        memcpy(uv,&At<float>(v,0x230),sizeof uv);
        memcpy(extent,&At<unsigned>(r,0xA0),sizeof extent);
        SwapTargets();
        supersampling::Dimensions(targets,low);
        At<Size>(v,0x3C) = At<Size>(r,0xA0) = low;
        At<float>(v,0x2C) = float(low.w);
        At<float>(v,0x30) = float(low.h);
        float offset = Global<float>(0x1F67608);
        At<float>(v,0x230) = .5f;
        At<float>(v,0x234) = -.5f;
        At<float>(v,0x238) = .5f + offset/low.h;
        At<float>(v,0x23C) = .5f + offset/low.w;
        accepted = false;
        return true;
    }
} scene;

IDirect3DTexture9* Color() {
    auto handle = Global<char*>(0x1FFCC58);
    return handle ? *reinterpret_cast<IDirect3DTexture9**>(handle-4) : nullptr;
}

bool Copy(IDirect3DDevice9* device, IDirect3DTexture9* src, D3DTEXTUREFILTERTYPE filter) {
    auto color = Color();
    IDirect3DSurface9 *a=nullptr, *b=nullptr;
    bool ok = device && src && color && SUCCEEDED(src->GetSurfaceLevel(0,&a)) &&
        SUCCEEDED(color->GetSurfaceLevel(0,&b)) && SUCCEEDED(device->StretchRect(a,nullptr,b,nullptr,filter));
    if (a) a->Release();
    if (b) b->Release();
    return ok;
}

void __fastcall Views(void* renderer, void*) {
    bool scaled = scene.Begin(renderer);
    ((void(__thiscall*)(void*))0xCE32F0)(renderer);
    if (scaled && (!accepted || refused)) scene.Restore(); // menu, capture or rejected view
}

// The producer can abandon the frame without calling Resolve (e.g. lost
// depth). Restore before downstream effects and show the current scene.
unsigned __fastcall Post(void* renderer, void*, unsigned group, unsigned pre) {
    if (scene.renderer==renderer && group==5 && !pre) {
        auto source = Color();
        scene.Restore();
        if (!Copy(Global<IDirect3DDevice9*>(0x2079CCC),source,D3DTEXF_LINEAR))
            Refuse("spatial copy failed");
    }
    return originalPost(renderer,group,pre);
}

void OutputSize(unsigned w, unsigned h, unsigned& x, unsigned& y) {
    x=y=0;
    if (!Available(Global<IDirect3DDevice9*>(0x2079CCC)) ||
        w!=info.width || h!=info.height || (mode>1 && !scene.renderer)) return;
    ub::temporalPhases = info.phases;
    x=info.outputWidth;
    y=info.outputHeight;
    accepted=true;
}

#ifndef UB_RELEASE
void Stats(LONGLONG ticks) {
    elapsed+=ticks;
    if (++calls%1024) return;
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    UbFsrInfo now;
    MEMORYSTATUSEX m{sizeof m};
    if (SUCCEEDED(api->GetInfo(&now)) && GlobalMemoryStatusEx(&m)) {
        if (helperMethod) {
            ub::Log("%s: %u frames, render %.2f us, VA free %u MiB",MethodName(),calls,
                1.e6*elapsed/hz.QuadPart/calls,unsigned(m.ullAvailVirtual>>20));
            return;
        }
        ub::Log("FSR 3.1: %u frames, render %.2f us, CS %.2f us, GPU %.2f us (%u samples), VA free %u MiB",
            calls,1.e6*elapsed/hz.QuadPart/calls,now.frames ? double(now.recordUs)/now.frames : 0.,
            now.gpuSamples ? double(now.gpuUs)/now.gpuSamples : 0.,now.gpuSamples,unsigned(m.ullAvailVirtual>>20));
    }
}

#endif
bool Resolve(const ub::TemporalInputs& t) {
    if (t.version!=1 || t.bytes!=sizeof(t) || !Available(t.device)) return false;
#ifndef UB_RELEASE
    LARGE_INTEGER start,end;
    QueryPerformanceCounter(&start);
#endif
    UbFsrFrame f;
    f.color=t.sceneColor;
    f.depth=t.depth;
    f.motion=t.motion;
    f.reactive=t.reactive;
    f.composition=t.composition;
    f.output=t.output;
    f.width=t.renderWidth;
    f.height=t.renderHeight;
    f.outputWidth=t.outputWidth;
    f.outputHeight=t.outputHeight;
    f.jitterX=t.jitterX;
    f.jitterY=t.jitterY;
    f.fovY=t.verticalFov;
    f.nearPlane=t.nearPlane;
    f.elapsedMs=t.elapsedMs;
    f.reset=t.reset;
    if (FAILED(api->Resolve(&f))) {
        Refuse("frame rejected");
        return false;
    }
    if (scene.renderer) {
        scene.Restore();
        if (!Copy(t.device,t.output,D3DTEXF_NONE)) {
            Copy(t.device,t.sceneColor,D3DTEXF_LINEAR);
            Refuse("output copy failed");
            return false;
        }
    }
    ub::temporalResolvedPresent = ub::Shared().presents;
#ifndef UB_RELEASE
    QueryPerformanceCounter(&end);
    Stats(end.QuadPart-start.QuadPart);
#endif
    if (!announced) {
        if (helperMethod)
            ub::Log("%s: %ux%u -> %ux%u, requested upscale64.exe",MethodName(),
                f.width,f.height,f.outputWidth,f.outputHeight);
        else ub::Log("FSR 3.1: %ux%u -> %ux%u, FP16 %u, SDK phases %u, %u KiB",
            f.width,f.height,f.outputWidth,f.outputHeight,info.fp16,info.phases,info.memoryKiB);
        announced=true;
    }
    return true;
}

void Reset() {
    scene.Restore();
    scene.reduced.reset();
    if (api) api->Release();
    api=nullptr;
    info={};
    refused=announced=accepted=false;
#ifndef UB_RELEASE
    calls=0;
    elapsed=0;
#endif
    ub::temporalResolvedPresent=~0u;
}

// The stock MSAA control still reads and writes its own setting. Only the
// two resource creation paths see one sample. Check both before changing either.
bool SingleSample() {
    if (memcmp((void*)0x18B8627,"\x8B\x0D\xBC\xA8\xFF\x01",6) ||
        memcmp((void*)0x130E7E8,"\xA1\xBC\xA8\xFF\x01",5)) {
        Refuse("unexpected sample selection");
        return false;
    }
    return ub::PatchBytes(0x18B8627,"\xB9\x01\x00\x00\x00\x90","\x8B\x0D\xBC\xA8\xFF\x01",6,"FSR single sample on D3D9") &&
           ub::PatchBytes(0x130E7E8,"\xB8\x01\x00\x00\x00","\xA1\xBC\xA8\xFF\x01",5,"FSR single sample on RHI");
}

int Scale(float percent) {
    if (!(percent > 0 && percent < 100)) return 10000;
    return std::max(4, int(percent*100+.5f));
}

bool Early() {
    const int smoothing = ub::CfgInt("Graphics","EdgeSmoothing",1);
    // FSR 4, DLSS and XeSS share this path; the renderer runs them through upscale64.exe.
    const bool upscale = smoothing>=int(ub::Smoothing::Fsr4) && smoothing<=int(ub::Smoothing::Xess);
    bool player = smoothing==int(ub::Smoothing::Fsr31) || upscale;
    int scale = Scale(ub::CfgFloat("Graphics","SceneScale",100));
    mode = player ? (scale==10000 ? 1 : 5) : 0;
#ifndef UB_RELEASE
    if (!player && ub::CfgInt("Harness","Temporal",0)==1) {
        int preset=ub::CfgInt("Harness","Fsr31",0);
        if (preset>=1 && preset<=4) mode=preset;
    }
    forceFailure=ub::CfgBool("Harness","FsrFail",false);
#endif
    if (!mode) return true;
    if (upscale) {
        helperMethod=smoothing;
        helperScale=scale;
    }
    if (!ub::Registered("TemporalInputs") || !ub::Registered("GraphicsEffects") ||
        !ub::CfgBool("Modules","TemporalInputs",true) || !ub::CfgBool("Modules","GraphicsEffects",true) ||
        !ub::CfgBool("Graphics","ReadableDepth",true)) {
        Refuse("missing temporal inputs");
        return true;
    }
    if (mode>1) {
        if (memcmp((void*)0xCE7EF7,"\x89\x86\x30\x02\x00\x00",6) ||
            memcmp((void*)0xCE6CDC,"\xE8\x0F\xC6\xFF\xFF",5)) {
            Refuse("unexpected scene route");
            return false;
        }
        if (!supersampling::InstallPost((void*)Post,(void**)&originalPost) ||
            !supersampling::InstallViews((void*)Views)) return false;
    }
    if (!SingleSample()) return false;
    if (!upscale) {
        char value[16] = {char('0'+mode),0};
        if (mode==5) sprintf_s(value,"s%04d",scale);
        SetEnvironmentVariableA("DXVK_UNBOUND_FSR31",value);
    }
    ub::fsrActive=true;
    ub::temporalResolve=Resolve;
    ub::temporalOutputSize=OutputSize;
    ub::temporalFailure=Refuse;
    if (ub::CfgInt("Graphics","Supersampling",100)>100 || ub::CfgFloat("Graphics","KeepFps",0)>0)
        ub::Log("%s: Supersampling and Minimum frame rate inactive, using Scene size",MethodName());
    ub::EffectHooks hooks{};
    hooks.onReset=Reset;
    ub::RegisterEffect(hooks);
    return true;
}
} // namespace fsr31
UB_MODULE(fsr31, "Fsr31", fsr31::Early, nullptr, nullptr, nullptr);
