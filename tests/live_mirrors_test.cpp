// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#include "../src/render/live_mirrors.cpp"
#include <cassert>

namespace ub {
int detail = 1;
int MirrorDetail() { return detail; }
void RegisterEffect(const EffectHooks&) {}
void DeviceStateGuard::Begin(IDirect3DDevice9*,int,int,int) { assert(false); }
DeviceStateGuard::~DeviceStateGuard() {}
bool EnsurePixelShader(IDirect3DDevice9*,IDirect3DDevice9*&,IDirect3DPixelShader9*&,const DWORD*) {
    assert(false); return false;
}
bool DrawFullscreen(IDirect3DDevice9*,UINT,UINT,float,float,float,float,IDirect3DPixelShader9*,float) {
    assert(false); return false;
}
bool RenderTarget::Ensure(IDirect3DDevice9* d, UINT width, UINT height, D3DFORMAT f) {
    w = width; h = height; owner = d; fmt = f;
    tex = (IDirect3DTexture9*)this;
    surf = (IDirect3DSurface9*)d;
    return true;
}
void RenderTarget::Release() { *this = {}; }
}

namespace {
const MirrorPlane face{{0,0,-1},-100,{-50,-50,100},{50,50,100}};
void Geometry() {
    Window w{};
    auto plane = face;
    float view[16]{}, proj[16]{}, eye[3]{};
    view[0] = view[5] = view[10] = view[15] = proj[0] = proj[5] = proj[10] = proj[11] = 1;
    assert(w.Init(plane) && w.count == 4);
    assert(Area(w,eye,view,proj) == .25f);
    view[12] = 100;
    assert(Area(w,eye,view,proj) == .125f);
    view[12] = 151;
    assert(!Area(w,eye,view,proj));
    view[12] = 0;
    eye[2] = 120;
    assert(!Area(w,eye,view,proj));
    eye[2] = 0;
    plane.normal[0] = NAN;
    assert(!w.Init(plane));
    plane = face;
    plane.d += 1;
    assert(!w.Init(plane));
    assert(w.Init({{-.57735027f,-.57735027f,-.57735027f},0,{-2,-2,-2},{2,2,2}}) && w.count == 6);
    assert(w.Init({{-1,0,0},-10,{10,-100,-100},{10,100,100}}));
    float area = Area(w,eye,view,proj);
    assert(area > .44f && area < .46f);
    for (int i = 0; i < 512; ++i) {
        float p[16]{};
        p[0] = p[5] = p[11] = 1;
        p[2] = .77f; p[6] = .19f; p[10] = 1.01f; p[14] = -6;
        float x = game::Uniform(.06f,.93f), y = game::Uniform(.06f,.93f);
        Args args{};
        args.w = 2560; args.h = 1440;
        args.projection = p;
        Crop(args,{x-.05f,y-.05f,x+.05f,y+.05f},false);
        float px = args.x + args.w*(1+(2*x-1)*p[0]+p[8])*.5f;
        float py = args.y + args.h*(1-(1-2*y)*p[5]-p[9])*.5f;
        assert(std::abs(px-x*2560) < .001f && std::abs(py-y*1440) < .001f);
        assert(p[2] == .77f && p[6] == .19f && p[10] == 1.01f && p[14] == -6);
    }
    // A sliver is widened, not drawn as the full view. It stays inside the
    // target, covers its margin where there is room, and keeps its texels.
    for (float x : {0.f,.001f,.3f,.999f}) for (float y : {0.f,.5f,.999f}) {
        float p[16]{};
        p[0] = p[5] = p[11] = 1;
        Args args{};
        args.w = 1280; args.h = 720;
        args.projection = p;
        Crop(args,{x,y,x+.001f,y+.001f},false);
        assert(args.w == 32 && args.h == 32);
        assert(args.x >= 0 && args.y >= 0 && args.x+32 <= 1280 && args.y+32 <= 720);
        assert(args.x <= std::max(0.f,x*1280-11) && args.x+32 >= std::min(1280.f,(x+.001f)*1280+12));
        assert(args.y <= std::max(0.f,y*720-11) && args.y+32 >= std::min(720.f,(y+.001f)*720+12));
        float px = args.x + args.w*(1+(2*x-1)*p[0]+p[8])*.5f;
        float py = args.y + args.h*(1-(1-2*y)*p[5]-p[9])*.5f;
        assert(std::abs(px-x*1280) < .001f && std::abs(py-y*720) < .001f);
    }
    for (int mode = 0; mode <= 2; ++mode) {
        auto d = Dimensions({2560,1440},mode);
        assert(d.w == (640u << mode) && d.h == (360u << mode));
    }
}
int draws, copies;
int fail;
bool reduced, sliver;
void __fastcall Inspect(void* renderer, void*) {
    assert(ub::extraMirrorTarget && At<void*>(renderer,0x10) == ub::extraMirrorTarget);
    assert(At<unsigned>(renderer,0x48) == 1);
    auto v = At<void*>(renderer,0x44);
    UINT margin = reduced ? 0 : 25;
    if (sliver) assert(At<unsigned>(v,0x3C) >= 32 && At<unsigned>(v,0x3C) < 40 && active.right == LONG(picture.w));
    else assert(At<unsigned>(v,0x3C) == picture.w/2+margin);
    assert(At<unsigned>(v,0x40) == picture.h/2+margin);
    assert(At<float>(v,0x24) == active.left && At<float>(v,0x28) == active.top);
    assert(At<float>(v,0x244) > 0 && !Global<int>(0x1FFD9EC));
    assert(!ub::MirrorPicture(ids[0]));
    ub::extraMirrorWidth = At<UINT>(renderer,0xA0);
    ub::extraMirrorHeight = At<UINT>(renderer,0xA4);
    // The stock colour clear uses the target getters, not the view size.
    // A cropped probe must leave the rest of the main scene untouched.
    auto target = At<void*>(renderer,0x10);
    using GetSize = UINT(__thiscall*)(void*);
    UINT clearW = ((GetSize)ub::VT(target,8))(target);
    UINT clearH = ((GetSize)ub::VT(target,12))(target);
    assert(clearW == (reduced ? picture.w : ub::extraMirrorWidth));
    assert(clearH == (reduced ? picture.h : ub::extraMirrorHeight));
    ++draws;
}
void __fastcall Resolve(void* rhi,void*,void* handle,int keep,void* region) {
    assert(handle && handle != Global<void*>(0x1FFCC5C));
    assert(static_cast<void**>(handle)[-1] == picture.surf);
    assert(!At<void*>(handle,0) && !At<void*>(handle,8));
    using ResolveFn = void(__thiscall*)(void*,void*,int,void*);
    ((ResolveFn)0x18B8F90)(rhi,handle,keep,region);
}
bool msaa;
HRESULT WINAPI Desc(void*, D3DSURFACE_DESC* d) {
    *d = {};
    d->Width = 2560; d->Height = 1440;
    if (msaa) d->MultiSampleType = D3DMULTISAMPLE_4_SAMPLES;
    return S_OK;
}
HRESULT WINAPI Copy(void*, void*, RECT* src, void*, RECT* dst, D3DTEXTUREFILTERTYPE filter) {
    if (msaa) {
        assert(src->right==1 && dst->bottom==1 && filter==D3DTEXF_NONE);
        ++copies;
        return D3DERR_INVALIDCALL;
    }
    assert(!src->left && !src->top && !dst->left && !dst->top);
    if (!copies) {
        assert(filter==D3DTEXF_NONE && src->right==dst->right && src->bottom==dst->bottom);
        assert(dst->right*(reduced ? 2 : 1)==active.right-active.left);
    } else {
        assert(filter==D3DTEXF_LINEAR && dst->right==(src->right+1)/2 && dst->bottom==(src->bottom+1)/2);
    }
    return ++copies==fail ? E_FAIL : S_OK;
}
void Pictures() {
    alignas(16) char renderer[0x110]{}, view[0x250]{}, rhi[0x20]{}, back[0x20]{};
    void* views[]{view};
    At<void*>(renderer,4) = views;
    At<int>(renderer,8) = At<int>(renderer,0x48) = 1;
    At<void*>(renderer,0x44) = view;
    At<Size>(view,0x3C) = {2560,1440};
    for (int n : {0,20,40,60}) At<float>(view,0x50+n) = 1;
    for (int n : {0,20,40,44}) At<float>(view,0x90+n) = 1;
    At<float>(view,0xC8) = -1;
    void* methods[40]{};
    methods[12] = (void*)Desc;
    methods[34] = (void*)Copy;
    void** obj = methods;
    void* table[40]{};
    table[0x7C/4] = (void*)Resolve;
    At<void*>(rhi,0) = table;
    At<void*>(rhi,0x10) = &obj;
    At<void*>(rhi,0x14) = back;
    At<void*>(back,8) = &obj;
    Global<void*>(0x1FF8AF0) = rhi;
    Global<Size>(0x1FFCC1C) = {2560,1440};
    Global<void*>(0x1FFCC5C) = back+12;
    Global<int>(0x1FFD9EC) = 7;
    assert(ub::AddMirror(face)<0);
    Ready();
    // Move two neighbouring panes past equal projected area. Either side
    // of the handoff must pass through the still before the winner changes.
    auto left = face, right = face;
    left.boxMin[0]=-120; left.boxMax[0]=-20;
    right.boxMin[0]=20; right.boxMax[0]=120;
    assert(ub::AddMirror(left)>0 && ub::AddMirror(right)>0);
    float previous=1;
    for (int i=-200;i<=200;++i) {
        At<float>(view,0x80)=i*.01f;
        float value=0;
        int winner=Choose(view,value);
        if (i) assert(winner==(i<0 ? 1 : 0));
        assert(std::abs(value-previous)<.011f);
        if (std::abs(i)<=15) assert(value==0);
        if (std::abs(i)==200) assert(value==1);
        previous=value;
    }
    ub::ClearMirrors();
    At<float>(view,0x80)=0;
    // The renderer embeds FSceneViewFamily at +4. The constructor gets
    // a family, not a renderer. Only the selected resource may be cropped.
    assert(front.Init(face));
    float projection[16]{};
    Args args{};
    args.family = args.parent = renderer+4;
    args.w = 2560; args.h = 1440;
    args.projection = projection;
    ub::facadeTarget = back;
    Adjust(&args);
    assert(args.w == 2560 && args.h == 1440);
    At<void*>(renderer,0x10) = back;
    Adjust(&args);
    assert(args.w == 1305 && args.h == 745);
    ub::facadeTarget = nullptr;
    auto narrow = face;
    narrow.boxMin[0] = 0;
    const int a = ub::AddMirror(narrow), b = ub::AddMirror(face);
    assert(a>0 && b>a);
    float mix = 0;
    At<float>(view,0x1D8) = 83;
    assert(Choose(view,mix)==1 && std::abs(mix-.5f)<1.e-5f);
    At<float>(view,0x1D8) = 0;
    At<float>(view,0x80) = -100;
    assert(Choose(view,mix)==0 && mix==0); // equal areas fade through the still
    At<float>(view,0x80) = 0;
    source = renderer;
    for (int i=0; i<9; ++i) {
        sourceFrame = ++ub::Shared().presents;
        ub::detail = i%3;
        copies = 0;
        fail = i==3 ? 1 : i>=5 ? i-3 : 0;
        reduced = i == 4;
        At<Size>(view,0x3C) = reduced ? Size{1280,720} : Size{2560,1440};
        assert(!ub::MirrorPicture(a));
        assert(bool(ub::MirrorPicture(b)) == !fail);
        assert(bool(ub::MirrorPicture(b)) == !fail);
        assert(draws==i+1 && copies==(fail ? fail : 5) && Global<int>(0x1FFD9EC)==7);
        RECT crop;
        SIZE full, mean;
        assert(ub::MirrorLighting(b,crop,full,mean)==(fail ? nullptr : &quarterSize));
        if (!fail) {
            assert(full.cx==LONG(picture.w) && crop.left==active.left);
            assert(mean.cx==LONG((ub::extraMirrorWidth+15)/16));
            assert(mean.cy==LONG((ub::extraMirrorHeight+15)/16));
        }
        assert(ub::MirrorWeight(b) == (fail ? 0.f : 1.f));
        assert(!ub::MirrorPicture(a));
    }
    // Bring the window in from the right edge. The second scene is drawn only
    // from 0.08% of the screen on, and its weight grows from 0 without a step.
    ub::detail = 1;
    fail = 0;
    reduced = false;
    At<Size>(view,0x3C) = {2560,1440};
    float last = 0;
    int skipped = 0;
    for (int i=0; i<=400; ++i) {
        float units = i*.01f, area = units/400; // of a screen 200 units wide, half its height
        At<float>(view,0x80) = 150-units;
        sourceFrame = ++ub::Shared().presents;
        copies = 0;
        sliver = true;
        int before = draws;
        bool live = ub::MirrorPicture(b) != nullptr;
        assert(live == bool(ub::MirrorPicture(b)) && draws-before == int(live));
        float now = ub::MirrorWeight(b);
        assert(live == (now > 0) && now >= last && now-last < .006f);
        assert(live || (!ub::MirrorLighting(b,active,filtered,filtered) && !copies));
        if (area < .00077f) { assert(!live); ++skipped; }
        if (area > .0008f) assert(live);
        last = now;
    }
    assert(last == 1 && skipped > 30);
    sliver = false;
    At<float>(view,0x80) = 0;
    const int drawn = draws;
    // No nested draw on a driver that cannot resolve a cropped MSAA RT.
    msaa = true;
    copies = 0;
    for (int i=0;i<3;++i) {
        sourceFrame = ++ub::Shared().presents;
        assert(!ub::MirrorPicture(b) && draws==drawn && copies==1);
    }
    Reset();
    assert(!checkedResolve && !canResolve && !picture.tex);
    msaa = false;
    ++ub::Shared().presents;
    assert(!ub::MirrorPicture(b)); // expired view
    sourceFrame = ub::Shared().presents;
    At<float>(view,0x1D8) = 140;
    assert(!ub::MirrorPicture(b) && draws==drawn);
    ub::ClearMirrors();
    assert(!ub::MirrorPicture(b) && ub::AddMirror(face)>b);
    Reset();
    assert(!picture.tex && !halfSize.tex && !quarterSize.tex);
}
}
int main() {
    Geometry();
    game::Load();
    auto math = LoadLibraryExW(L"d3dx9_35.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(math);
    Global<FARPROC>(0x1A8BC4C) = GetProcAddress(math,"D3DXMatrixInverse");
    game::Call(0xF9C1B2,(void*)View);
    game::Jump(0xCE6C80,(void*)Inspect);
    Pictures();
    FreeLibrary(math);
    puts("window clip, selection, slivers, stock probe, single draw, copy failure and reset passed");
}
