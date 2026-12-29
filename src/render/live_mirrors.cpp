// One optional reflection for flat windows, requested by glass_reflections.
// All entry points are render-thread only. No game UObject is retained.
#include "../core/core.h"
#include "effects.h"
#include "mirrors.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
using ub::At;
using ub::Global;
using ub::MirrorPlane;

struct Point { float v[3]; };
float Side(const MirrorPlane& p, const float* x) {
    return p.normal[0]*x[0] + p.normal[1]*x[1] + p.normal[2]*x[2] - p.d;
}
struct Window {
    MirrorPlane p;
    Point center;
    Point corners[12];
    int count;

    // Intersect the actual plane with the 12 box edges once. A projected
    // bounding rectangle alone would win even when the window is edge-on.
    bool Init(const MirrorPlane& plane) {
        *this = {};
        p = plane;
        if (!std::isfinite(p.d)) return false;
        int axis = 0;
        float square = 0;
        for (int a = 0; a < 3; ++a) {
            if (!std::isfinite(p.boxMin[a]) || !std::isfinite(p.boxMax[a]) || p.boxMin[a] > p.boxMax[a]) return false;
            square += p.normal[a]*p.normal[a];
            if (std::abs(p.normal[a]) > std::abs(p.normal[axis])) axis = a;
        }
        if (!(std::abs(square-1.f) < .001f)) return false;
        for (int a = 0; a < 3; ++a) if (std::abs(p.normal[a]) > 1.e-6f) {
            int b = (a+1)%3, c = (a+2)%3;
            for (int i = 0; i < 4; ++i) {
                Point x{};
                x.v[b] = i & 1 ? p.boxMax[b] : p.boxMin[b];
                x.v[c] = i & 2 ? p.boxMax[c] : p.boxMin[c];
                x.v[a] = -Side(p,x.v)/p.normal[a];
                if (x.v[a] < p.boxMin[a]-.01f || x.v[a] > p.boxMax[a]+.01f) continue;
                bool duplicate = false;
                for (int k = 0; k < count; ++k) {
                    const auto& y = corners[k].v;
                    if (std::abs(x.v[0]-y[0]) + std::abs(x.v[1]-y[1]) + std::abs(x.v[2]-y[2]) < .01f)
                        duplicate = true;
                }
                if (!duplicate) corners[count++] = x;
            }
        }
        if (count < 3 || count > 6) return false;
        center = {};
        for (int i = 0; i < count; ++i) for (int a = 0; a < 3; ++a) center.v[a] += corners[i].v[a]/count;
        auto angle = [&](const Point& x) {
            int a = (axis+1)%3, b = (axis+2)%3;
            return std::atan2(x.v[b]-center.v[b], x.v[a]-center.v[a]);
        };
        std::sort(corners, corners+count, [&](const Point& x, const Point& y) { return angle(x) < angle(y); });
        return true;
    }
};

struct Clip { float x,y,w; };
Clip Project(const float* v, const float* p, const Point& x) {
    auto dot = [&](int i) { return x.v[0]*v[i] + x.v[1]*v[4+i] + x.v[2]*v[8+i] + v[12+i]; };
    float r = dot(0), u = dot(1), f = dot(2);
    return {r*p[0] + f*p[8], u*p[5] + f*p[9], f};
}
float Edge(Clip v, int i) {
    switch (i) {
        case 0: return v.w - 1.f;
        case 1: return v.w + v.x;
        case 2: return v.w - v.x;
        case 3: return v.w + v.y;
        default: return v.w - v.y;
    }
}
struct Bounds { float left=1, top=1, right=0, bottom=0; };
float Area(const Window& window, const float* eye, const float* view, const float* proj, Bounds* bounds = nullptr) {
    if (window.count < 3 || !(Side(window.p, eye) > 1.f)) return 0;
    Clip a[18], b[18];
    Clip *in = a, *out = b;
    int n = window.count;
    for (int i = 0; i < n; ++i) in[i] = Project(view, proj, window.corners[i]);
    // Clip the convex polygon in homogeneous coordinates, including glass
    // crossing the eye plane. Each clip adds at most one vertex.
    for (int k = 0; k < 5; ++k) {
        int m = 0;
        Clip prev = in[n-1];
        float before = Edge(prev,k);
        for (int i = 0; i < n; ++i) {
            Clip now = in[i];
            float after = Edge(now,k);
            if ((before >= 0) != (after >= 0)) {
                float t = before/(before-after);
                out[m++] = {prev.x + t*(now.x-prev.x), prev.y + t*(now.y-prev.y), prev.w + t*(now.w-prev.w)};
            }
            if (after >= 0) out[m++] = now;
            prev = now;
            before = after;
        }
        if (m < 3 || m > n+1) return 0;
        std::swap(in,out);
        n = m;
    }
    float sum = 0;
    Clip prev = in[n-1];
    for (int i = 0; i < n; ++i) {
        Clip v = in[i];
        if (bounds) {
            float x = .5f + .5f*v.x/v.w, y = .5f - .5f*v.y/v.w;
            bounds->left = std::min(bounds->left,x);
            bounds->top = std::min(bounds->top,y);
            bounds->right = std::max(bounds->right,x);
            bounds->bottom = std::max(bounds->bottom,y);
        }
        sum += (prev.x*v.y - prev.y*v.x)/(prev.w*v.w);
        prev = v;
    }
    return std::abs(sum)*.125f;
}

constexpr int capacity = 64;
Window windows[capacity];
int used, serial, ids[capacity];
bool enabled;
void* source;
unsigned sourceFrame, chosenFrame = ~0u, attemptedFrame = ~0u;
int chosen = -1;
Bounds bounds;
RECT active;
Window front;
float weight;
ub::RenderTarget picture;
ub::RenderTarget halfSize, quarterSize;
IDirect3DPixelShader9* coverageShader;
IDirect3DDevice9* coverageDevice;
bool checkedResolve, canResolve;
SIZE filtered;
bool valid;
struct Size { UINT w,h; };
Size Dimensions(Size view, int mode) {
    if (mode == 2) return view;
    Size half{(view.w+1)/2, (view.h+1)/2};
    return mode == 1 ? half : Size{std::min(half.w,640u),std::min(half.h,360u)};
}
void Reset() {
    if (coverageShader) coverageShader->Release();
    coverageShader = nullptr;
    coverageDevice = nullptr;
    checkedResolve = canResolve = false;
    picture.Release();
    halfSize.Release();
    quarterSize.Release();
    valid = false;
    chosen = -1;
    weight = 0;
}
bool Prepare() {
    int detail = ub::MirrorDetail();
    auto rhi = Global<void*>(0x1FF8AF0);
    auto dev = rhi ? At<IDirect3DDevice9*>(rhi,0x10) : nullptr;
    auto back = rhi ? At<void*>(rhi,0x14) : nullptr;
    auto level = back ? At<IDirect3DSurface9*>(back,8) : nullptr;
    D3DSURFACE_DESC desc{};
    if (!dev || !level || detail < 0 || FAILED(level->GetDesc(&desc))) return false;
    Size scene = Global<Size>(0x1FFCC1C);
    Size size = Dimensions({std::min(desc.Width,scene.w),std::min(desc.Height,scene.h)},detail);
    if (size.w < 2 || size.h < 2) return false;
    return picture.Ensure(dev,size.w,size.h,D3DFMT_A16B16G16R16F) &&
           halfSize.Ensure(dev,(size.w+1)/2,(size.h+1)/2,picture.fmt) &&
           quarterSize.Ensure(dev,(size.w+3)/4,(size.h+3)/4,picture.fmt);
}

// CE48C7 starts the stock scene's capture iterator. ESI is the main
// renderer. Glass requests a picture immediately after this loop, while
// its view is alive and before the main draw has touched SceneColor.
void __fastcall Start(void* iterator, void* renderer) {
    source = renderer;
    sourceFrame = ub::Shared().presents;
    ((void(__thiscall*)(void*))0x403600)(iterator);
}
__declspec(naked) void Iterator() {
    __asm { mov edx, esi }
    __asm { jmp Start }
}

int Choose(const void* v, float& mix) {
    const float* eye = &At<float>(v,0x1D0);
    const float* view = &At<float>(v,0x50);
    const float* proj = &At<float>(v,0x90);
    if (proj[11] != 1 || proj[15] != 0) return -1;
    float best = 0, second = 0;
    int winner = -1;
    for (int i = 0; i < used; ++i) {
        Bounds box;
        float area = Area(windows[i],eye,view,proj,&box);
        if (area > best) { second = best; best = area; winner = i; bounds = box; }
        else if (area > second) second = area;
    }
    if (winner < 0) return -1;
    // Fade through the still when two windows exchange places, and at
    // grazing incidence. Depends on projected area, not frame count. The
    // area ramp starts at 0.08% of the screen: a smaller sliver would show
    // at most 3% of the live picture and still cost the whole second scene.
    mix = std::clamp(std::min((best-second)*128.f-.1f, (Side(windows[winner].p,eye)-1.f)/32.f),0.f,1.f);
    mix *= mix*(3.f-2.f*mix);
    return winner;
}

// FSceneView constructor arguments at F9C1B2. Crop the reflected view
// before the engine builds its frustum. Keep z and w (oblique clip)
// untouched and place the result at the same screen-aligned texels.
struct Args {
    void* family;
    void* state;
    int index;
    void* parent;
    void* unused;
    void* actor;
    unsigned options[3];
    float x,y,w,h;
    float* view;
    float* projection;
    unsigned colors[5];
    float distanceSquared;
    unsigned rest[2];
};
static_assert(sizeof(Args) == 23*4 && offsetof(Args, projection) == 14*4);
void Crop(Args& a, Bounds box, bool extra) {
    if (a.x || a.y || a.w < 64 || a.h < 64 || a.w > 16384 || a.h > 16384) return;
    // Include a margin for bilinear taps, small bevels and integer rounding.
    int x = std::max(0, int(box.left*a.w)-12), y = std::max(0,int(box.top*a.h)-12);
    int w = std::min(int(a.w),int(box.right*a.w)+13)-x;
    int h = std::min(int(a.h),int(box.bottom*a.h)+13)-y;
    // Widen a sliver inside the target. Giving up here would draw the most
    // for the smallest windows.
    if (w < 32) { x = std::min(x,int(a.w)-32); w = 32; }
    if (h < 32) { y = std::min(y,int(a.h)-32); h = 32; }
    if (w == a.w && h == a.h) return;
    float sx = a.w/w, sy = a.h/h, tx = (a.w-2*x-w)/w, ty = (2*y+h-a.h)/h;
    for (int i = 0; i < 16; i += 4) {
        float* row = a.projection+i;
        row[0] = row[0]*sx + row[3]*tx;
        row[1] = row[1]*sy + row[3]*ty;
    }
    a.x = float(x); a.y = float(y); a.w = float(w); a.h = float(h);
    if (extra) {
        active = {x,y,x+w,y+h};
        // CE6E84 clears shared SceneColor to the target size, even though
        // CE7AB0 packs this view at (0,0). Report only the packed extent
        // on our temporary owner. The actual texture and UVs stay full size.
        auto owner = At<void*>(ub::extraMirrorTarget,0x1C); // resource+0x4C
        At<Size>(owner,0xBC) = {UINT(w),UINT(h)};
    }
}
void __fastcall Adjust(Args* a) {
    if (ub::extraMirrorTarget) {
        if (a->w == picture.w && a->h == picture.h) Crop(*a,bounds,true);
    } else if (ub::facadeTarget && At<void*>(a->family,0x0C) == ub::facadeTarget &&
               ub::MirrorDetail() == 1 && a->parent && At<int>(a->parent,4) == 1) {
        // The single Prologue reader occupies the front of S_C_06_02_F.
        // The stock 20,000-unit update volume is much larger than the pane.
        const auto v = *At<void**>(a->parent,0);
        Bounds box;
        if (v && Area(front,&At<float>(v,0x1D0),&At<float>(v,0x50),&At<float>(v,0x90),&box) > 0)
            Crop(*a,box,false);
    }
}
__declspec(naked) void View() {
    __asm {
        push ecx
        lea ecx, [esp+8]
        call Adjust
        pop ecx
        mov eax, 0BC6980h
        jmp eax
    }
}

// A resolve averages all four channels. SceneColor clears to (0,0,0,1)
// and opaque surfaces write view depth to alpha. MIN with 2 on alpha
// alone converts depth to 1 + coverage *per sample*, leaving linear RGB
// already premultiplied by coverage after the resolve.
bool PrepareResolve(IDirect3DSurface9* scene) {
    if (checkedResolve) return canResolve;
    checkedResolve = true;
    // Some native drivers reject partial MSAA resolves. Test the exact
    // surface pair before incurring a second scene on this device.
    RECT test{0,0,1,1};
    auto d = picture.owner;
    HRESULT hr = d->StretchRect(scene,&test,picture.surf,&test,D3DTEXF_NONE);
    // ps_3_0: mov oC0, c0
    constexpr DWORD code[]{D3DPS_VERSION(3,0),0x02000001,0x800f0800,0xa0e40000,D3DSIO_END};
    canResolve = SUCCEEDED(hr) && ub::EnsurePixelShader(d,coverageDevice,coverageShader,code);
    if (!canResolve) ub::Log("LiveMirrors: partial resolve or coverage shader unavailable (%08X), using still",hr);
    return canResolve;
}

bool MarkCoverage(IDirect3DSurface9* scene, UINT w, UINT h) {
    auto d = picture.owner;
    DWORD op, mask;
    if (FAILED(d->GetRenderState(D3DRS_BLENDOP,&op)) ||
        FAILED(d->GetRenderState(D3DRS_MULTISAMPLEMASK,&mask))) return false;
    ub::DeviceStateGuard state;
    state.Begin(d,0,2,1);
    D3DVIEWPORT9 vp{0,0,w,h,0,1};
    const float cap[]{0,0,0,2};
    bool ok = SUCCEEDED(d->SetRenderTarget(0,scene)) && SUCCEEDED(d->SetViewport(&vp)) &&
              SUCCEEDED(d->SetRenderState(D3DRS_MULTISAMPLEMASK,~0u)) &&
              SUCCEEDED(d->SetRenderState(D3DRS_COLORWRITEENABLE,D3DCOLORWRITEENABLE_ALPHA)) &&
              SUCCEEDED(d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE)) &&
              SUCCEEDED(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE)) &&
              SUCCEEDED(d->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_MIN)) &&
              SUCCEEDED(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE)) &&
              SUCCEEDED(d->SetPixelShaderConstantF(0,cap,1)) &&
              ub::DrawFullscreen(d,w,h,0,0,1,1,coverageShader);
    d->SetRenderState(D3DRS_BLENDOP,op);
    d->SetRenderState(D3DRS_MULTISAMPLEMASK,mask);
    return ok;
}

// Keep the exact sample grid, including at reduced resolution.
// The shader maps the original screen rectangle to this packed picture.
bool CopyPicture(IDirect3DSurface9* scene, bool msaa) {
    UINT w = ub::extraMirrorWidth, h = ub::extraMirrorHeight;
    if (!w || !h || w > picture.w || h > picture.h) return false;
    RECT from{0,0,LONG(w),LONG(h)};
    auto d = picture.owner;
    if ((msaa && !MarkCoverage(scene,w,h)) ||
        FAILED(d->StretchRect(scene,&from,picture.surf,&from,D3DTEXF_NONE))) {
        if (msaa) {
            canResolve = false;
            ub::Log("LiveMirrors: coverage resolve failed, using still until reset");
        }
        return false;
    }

    // Approximate the still's broad lighting in the live view. Reduce just
    // the drawn rectangle, reusing the two surfaces for the last two steps.
    auto src = picture.surf;
    for (auto dst : {halfSize.surf,quarterSize.surf,halfSize.surf,quarterSize.surf}) {
        RECT to{0,0,(from.right+1)/2,(from.bottom+1)/2};
        if (FAILED(d->StretchRect(src,&from,dst,&to,D3DTEXF_LINEAR))) return false;
        from = to;
        src = dst;
    }
    filtered = {from.right,from.bottom};
    return true;
}

bool Capture(void* main, const Window& window) {
    auto ref = Global<char*>(0x1FFCC5C);
    auto scene = ref ? At<IDirect3DSurface9*>(ref-4,0) : nullptr;
    D3DSURFACE_DESC desc{};
    if (!scene || FAILED(scene->GetDesc(&desc)) || !Prepare()) return false;
    bool msaa = desc.MultiSampleType != D3DMULTISAMPLE_NONE;
    if (msaa && !PrepareResolve(scene)) return false;
    // The stock probe builds its own reflected view, oblique clip plane,
    // viewport and renderer. It needs an actor position for distance culling
    // and a null volume link. The lightweight records live only for this call.
    alignas(16) char actor[0x1D0]{}, owner[0xD8]{}, resource[0x64]{}, probe[0x58]{};
    std::memcpy(actor+0xE8, window.center.v, sizeof window.center.v);
    At<uintptr_t>(owner,0) = 0x1C89188;
    At<void*>(owner,0xB4) = resource;
    At<Size>(owner,0xBC) = {picture.w,picture.h};
    At<unsigned char>(owner,0xC4) = 10; // PF_FloatRGBA
    ((void(__thiscall*)(void*,void*))0xE7F4D0)(resource,owner);
    At<unsigned>(resource,0x10) |= 1;
    // The probe resolves its target again after RenderFinish. Borrowing
    // SceneColor here swaps the scene's read/write textures (18B8F90),
    // turning every other frame white. A surface with no linked texture
    // makes this last resolve a no-op. The probe never retains the handle.
    void* surface[8]{};
    surface[2] = picture.surf;
    At<void*>(resource,0x34) = surface+3;
    uint64_t flags = 0x040233C213003202ull; // LitNoShadows
    float clear[4]{};
    using Init = void(__thiscall*)(void*,void*,void*,uint64_t*,float*,float,void*,void*,int,float,float,const MirrorPlane*,float,int);
    ((Init)0xF97C70)(probe,actor,owner,&flags,clear,0,nullptr,nullptr,0,0,0,&window.p,18000.f,0);
    int previous = Global<int>(0x1FFD9EC);
    Global<int>(0x1FFD9EC) = 0;
    ub::extraMirrorTarget = resource+0x30;
    ub::extraMirrorWidth = ub::extraMirrorHeight = 0;
    active = {0,0,LONG(picture.w),LONG(picture.h)};
    ((void(__thiscall*)(void*,void*))0xF9BC80)(probe,main);
    ub::extraMirrorTarget = nullptr;
    Global<int>(0x1FFD9EC) = previous;
    if (!ub::extraMirrorWidth || !ub::extraMirrorHeight) return false;

    // Copy the resolved linear rectangle before the next draw reuses it.
    // The FP16 texture is sampled directly by the window's material.
    ref = Global<char*>(0x1FFCC5C);
    auto result = ref ? At<IDirect3DSurface9*>(ref-4,0) : nullptr;
    if (!result || !CopyPicture(result,msaa)) return false;
    static bool reported;
    if (!reported) {
        ub::Log("LiveMirrors: first window %ux%u, SceneColor format %u samples %u, %s",
            ub::extraMirrorWidth,ub::extraMirrorHeight,desc.Format,desc.MultiSampleType,
            msaa ? "per-sample coverage" : "single sample");
        reported = true;
    }
    return true;
}
bool Early() {
    return ub::PatchCall(0xCE48C7,0x403600,(void*)Iterator,"window reflection view") &&
           ub::PatchCall(0xF9C1B2,0xBC6980,(void*)View,"mirror view bounds");
}
void Ready() {
    front.Init({{-1,0,0},27746,{-27746,2292,1483},{-27746,4493,7558}});
    enabled = ub::CfgBool("Modules","GraphicsEffects",true);
    if (enabled) ub::RegisterEffect({nullptr,nullptr,nullptr,nullptr,Reset});
}
} // namespace

int ub::AddMirror(const MirrorPlane& plane) {
    if (!enabled || used == capacity || !windows[used].Init(plane)) return -1;
    if (!used) Prepare(); // warm the target on registration, even outside the frustum
    if (serial == INT_MAX) serial = 0;
    ids[used] = ++serial;
    return ids[used++];
}
void ub::ClearMirrors() {
    used = 0;
    Reset();
}
IDirect3DTexture9* ub::MirrorPicture(int id) {
    if (id < 0 || !used || !source || sourceFrame != ub::Shared().presents || enlargedMirrorRenderer || extraMirrorTarget) return nullptr;
    if (chosenFrame != ub::Shared().presents) {
        chosenFrame = ub::Shared().presents;
        valid = false;
        auto view = At<int>(source,0x48) == 1 ? At<void*>(source,0x44) : nullptr;
        chosen = view ? Choose(view,weight) : -1;
    }
    if (chosen < 0 || ids[chosen] != id) return nullptr;
    if (attemptedFrame != ub::Shared().presents) {
        attemptedFrame = ub::Shared().presents;
        // At weight 0 the live shader and the still give the same picture
        // (glass_still.hlsl, composite), so null does not show as a jump.
        valid = weight > 0 && Capture(source,windows[chosen]);
    }
    return valid ? picture.tex : nullptr;
}
float ub::MirrorWeight(int id) {
    return valid && chosenFrame == ub::Shared().presents && chosen >= 0 && ids[chosen] == id ? weight : 0;
}
namespace ub {
const RenderTarget* MirrorLighting(int id, RECT& region, SIZE& full, SIZE& mean) {
    if (!MirrorWeight(id)) return nullptr;
    region = active;
    full = {LONG(picture.w),LONG(picture.h)};
    mean = filtered;
    return &quarterSize;
}
}
UB_MODULE(liveMirrors,"LiveMirrors",Early,Ready,nullptr,nullptr);
