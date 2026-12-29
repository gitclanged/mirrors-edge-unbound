// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#define UNBOUND_OFFLINE_TEST
#if __has_include("../build/shaders/glass_still.h") && __has_include("../build/shaders/glass_live.h") && __has_include("../build/shaders/glass_bake.h")
#include "../build/shaders/glass_bake.h"
#include "../build/shaders/glass_still.h"
#include "../build/shaders/glass_live.h"
#define TEST_FRAGMENTS
#else
const BYTE g_sh_glass_still[]{0}, g_sh_glass_live[]{0}, g_sh_glass_bake[]{0};
#endif
#include "../src/render/glass_reflections.cpp"

namespace ub {
void RegisterEffect(const EffectHooks&) {}
void DeviceStateGuard::Begin(IDirect3DDevice9*,int n,int v,int p) { CHECK(n==1 && v==2 && p==3); }
DeviceStateGuard::~DeviceStateGuard() {}
void SetSampler(IDirect3DDevice9*,DWORD n,IDirect3DBaseTexture9* tex,bool linear) {
    CHECK(!n && tex && linear);
}
int baked;
bool DrawFullscreen(IDirect3DDevice9*,UINT w,UINT h,float,float,float,float,IDirect3DPixelShader9*,float) {
    CHECK(w==side && h==side);
    ++baked;
    return true;
}
#ifdef UB_LIVE_MIRRORS
int AddMirror(const MirrorPlane&) { return -1; }
void ClearMirrors() {}
IDirect3DTexture9* MirrorPicture(int) { return nullptr; }
float MirrorWeight(int) { return .75f; }
RenderTarget low;
const RenderTarget* MirrorLighting(int id, RECT& region, SIZE& full, SIZE& mean) {
    region = {300,20,900,420};
    full = {1280,720};
    mean = {19,13};
    low.w = 320;
    low.h = 180;
    low.tex = (IDirect3DTexture9*)&low;
    return &low;
}
#endif
}

namespace {
int drawCount, resolved, copies, drops, generated, fail;
void __fastcall InspectFace(void* renderer, void*) {
    CHECK(renderer == capture.drawing && renderer == ub::enlargedMirrorRenderer);
    CHECK(!At<int>(renderer,0x3C));
    CHECK(At<void*>(renderer,0x10) == capture.target);
    auto view = At<void*>(renderer,0x44);
    CHECK(At<unsigned>(view,0x3C)==side && At<unsigned>(view,0x40)==side);
    Vec error = At<Vec>(view,0x1D0) - sites[0].Probe();
    CHECK(error.Dot(error)<.001f);
    capture.seen = true;
    ++drawCount;
}
void __fastcall Resolve(void*,void*,void* surface,int,void*) {
    CHECK(surface==Global<void*>(0x1FFCC5C));
    ++resolved;
}
HRESULT WINAPI Desc(void*,D3DSURFACE_DESC* desc) {
    desc->Width=2560;
    desc->Height=1440;
    return S_OK;
}
HRESULT WINAPI Create(void* obj,UINT size,UINT levels,DWORD usage,D3DFORMAT fmt,D3DPOOL pool,void** cube,HANDLE*) {
    CHECK(size==side && !levels && usage==(D3DUSAGE_RENDERTARGET|D3DUSAGE_AUTOGENMIPMAP));
    CHECK(fmt==(generated ? D3DFMT_A8R8G8B8 : D3DFMT_A16B16G16R16F) && pool==D3DPOOL_DEFAULT);
    *cube=obj;
    return S_OK;
}
HRESULT WINAPI Level(void* obj,UINT level,void** p) { CHECK(!level); *p=obj; return S_OK; }
HRESULT WINAPI Face(void* obj,unsigned face,UINT level,void** p) {
    CHECK(face==unsigned(generated ? ub::baked : copies) && !level);
    *p=obj;
    return S_OK;
}
HRESULT WINAPI Filter(void*,D3DTEXTUREFILTERTYPE f) { CHECK(f==D3DTEXF_LINEAR); return S_OK; }
void WINAPI Generate(void*) { ++generated; }
ULONG WINAPI Drop(void*) { ++drops; return 1; }
HRESULT WINAPI Shader(void* obj,const DWORD*,void** ps) { *ps=obj; return S_OK; }
HRESULT WINAPI BakeSampler(void*,DWORD n,DWORD key,DWORD value) {
    CHECK(!n && key==D3DSAMP_MIPFILTER && value==D3DTEXF_POINT);
    return S_OK;
}
HRESULT WINAPI Target(void*,DWORD n,void* surface) { CHECK(!n && surface); return S_OK; }
HRESULT WINAPI Constants(void*,UINT n,const float* data,UINT count) {
    CHECK(!n && count==3 && data[8+ub::baked/2]==((ub::baked&1)?-1.f:1.f));
    return S_OK;
}
HRESULT WINAPI Copy(void*,void*,RECT* box,void*,RECT*,DWORD filter) {
    CHECK(!box->left && !box->top && box->right==LONG(side) && box->bottom==LONG(side) && !filter);
    return ++copies==fail ? E_FAIL : S_OK;
}
void __fastcall NoCaptures(void*,void*) {}
void SixViews() {
    // Exercise the real engine's 2D probe, view constructor and teardown.
    // Only rendering, resolve and D3D calls are stand-ins.
    game::Call(0xF9B30D,(void*)DrawFace);
    game::Jump(0xCE6C80,(void*)InspectFace);
    void* methods[120]{};
    methods[2]=(void*)Drop;
    methods[12]=(void*)Desc;
    methods[14]=(void*)Filter;
    methods[16]=(void*)Generate;
    methods[18]=(void*)Level;
    methods[25]=(void*)Create;
    methods[34]=(void*)Copy;
    methods[37]=(void*)Target;
    methods[69]=(void*)BakeSampler;
    methods[106]=(void*)Shader;
    methods[109]=(void*)Constants;
    void* cubeMethods[120]{};
    memcpy(cubeMethods,methods,sizeof cubeMethods);
    cubeMethods[18]=(void*)Face;
    void** obj=cubeMethods;
    void** surface=methods;
    void* texture[]{&surface,nullptr};
    void* rhiTable[32]{};
    rhiTable[31]=(void*)Resolve;
    void* back[]{nullptr,nullptr,&surface,nullptr,nullptr,nullptr};
    void* rhi[]{rhiTable,nullptr,nullptr,nullptr,&obj,back};
    Global<void*>(0x1FF8AF0)=rhi;
    Global<void*>(0x1FFCC58)=texture+1;
    Global<void*>(0x1FFCC5C)=back;
    Global<unsigned>(0x1FFCC1C)=2560;
    Global<unsigned>(0x1FFCC20)=1440;
    Global<int>(0x1FFD9EC)=7;
    alignas(16) char view[0x250]{}, renderer[0x110]{};
    void* views[]{view};
    At<void*>(renderer,4)=views;
    At<int>(renderer,8)=1;
    At<float>(renderer,0x20)=2;
    At<int>(view,0x3C)=2560;
    At<int>(view,0x40)=1440;
    for (int i : {0,20,40,60}) At<float>(view,0x50+i)=1;
    At<Matrix>(view,0x90)=projection;
    for (fail=0;fail<=6;++fail) {
        drawCount=resolved=copies=drops=generated=ub::baked=0;
        photo.cube=Photograph(renderer,sites[0],(IDirect3DDevice9*)&obj);
        CHECK(bool(photo.cube)==!fail && generated==(fail ? 0 : 2));
        CHECK(ub::baked==(fail ? 0 : 6));
        CHECK(drawCount==6 && drawCount==resolved && copies==resolved);
        CHECK(!capture.target && !ub::enlargedMirrorRenderer && Global<int>(0x1FFD9EC)==7);
        Reset();
        CHECK(drops==copies*2+(fail ? 1 : 9));
        Forget();
    }

    // In play, the request no longer has canCapture. The two release
    // notifications must still cause exactly one rebuild on the next view.
    captures=(Render)NoCaptures;
    At<void*>(renderer,0x44)=view;
    At<int>(renderer,0x48)=1;
    wanted.store(1); // first site on the test renderer's null scene
    photo.site=sites;
    photo.cube=(IDirect3DCubeTexture9*)&obj;
    photo.tried=true;
    drawCount=resolved=copies=drops=generated=ub::baked=fail=0;
    Reset();
    Reset();
    CHECK(!photo.cube && !photo.tried && photo.recovering && drops==1);
    Begin(renderer,nullptr);
    Begin(renderer,nullptr);
    CHECK(photo.cube && photo.tried && !photo.recovering && drawCount==6 && ub::baked==6);
    Reset();
    Reset();
    wanted.store(2);
    Begin(renderer,nullptr);
    CHECK(photo.site==sites+1 && !photo.recovering && !photo.cube && !photo.tried && drawCount==6);
    Forget();
    mainView=nullptr;
}
void Geometry() {
    for (unsigned face=0;face<6;++face) {
        auto m=FaceView(face,{0,0,0});
        CHECK(m.m[face/2][2]==((face&1) ? -1.f : 1.f));
        Vec r{m.m[0][0],m.m[1][0],m.m[2][0]}, u{m.m[0][1],m.m[1][1],m.m[2][1]};
        Vec f{m.m[0][2],m.m[1][2],m.m[2][2]};
        CHECK(r.Cross(u).Dot(f)==1);
    }
    char view[0x250]{};
    At<int>(view,0x3C)=2560;
    At<int>(view,0x40)=1440;
    At<Matrix>(view,0x90)=projection;
    Row c[11];
    for (auto& s:sites) {
        auto p=s.Plane();
        CHECK(fabs(s.Center().Dot(s.Normal())-p.d)<.001f);
        At<Vec>(view,0x1D0)=s.Probe();
        At<Matrix>(view,0x50)=FaceView(0,s.Probe());
        CHECK(Parameters(c,s,view) && fabs(c[0].w-64)<.01f);
        Vec ray=c[4].xyz+c[2].xyz*1279.5f+c[3].xyz*719.5f;
        CHECK(fabs(ray.x-1)+fabs(ray.y)+fabs(ray.z)<.00001f);
        CHECK(c[5].xyz.x==s.lower.x && c[6].xyz.z==s.upper.z);
        // Half-resolution mirror and an additional 2:1 viewport scale.
        ub::extraMirrorWidth=300;
        ub::extraMirrorHeight=200;
        CHECK(LiveParameters(c,view)==ub::low.tex);
        CHECK(c[7].xyz.x==.25f && c[7].xyz.y==.25f);
        CHECK(c[7].xyz.x*601.5f+c[7].xyz.z==0 && c[7].xyz.y*41.5f+c[7].w==0);
        CHECK(c[8].xyz.z==299 && c[8].w==199 && c[9].w==12.5f/180);
        CHECK(c[10].xyz.z==0 && c[10].w==.75f);
        At<Vec>(view,0x1D0)=s.Center()-s.Normal();
        CHECK(!Parameters(c,s,view));
    }
}
DWORD states[16];
void* bound;
int calls, reject;
HRESULT WINAPI GetTexture(void*,DWORD,void** tex) { *tex=bound; return S_OK; }
HRESULT WINAPI SetTexture(void*,DWORD,void* tex) {
    if (++calls==reject) return E_FAIL;
    bound=tex;
    return S_OK;
}
HRESULT WINAPI GetSampler(void*,DWORD,DWORD key,DWORD* value) { *value=states[key]; return S_OK; }
HRESULT WINAPI SetSampler(void*,DWORD,DWORD key,DWORD value) {
    if (++calls==reject) return E_FAIL;
    states[key]=value;
    return S_OK;
}
void Samplers() {
    void* methods[70]{};
    methods[2]=(void*)Drop;
    methods[64]=(void*)GetTexture;
    methods[65]=(void*)SetTexture;
    methods[68]=(void*)GetSampler;
    methods[69]=(void*)SetSampler;
    void** obj=methods;
    auto d=(IDirect3DDevice9*)&obj;
    auto tex=(IDirect3DBaseTexture9*)methods;
    for (DWORD slot : {12,13,14}) for (reject=0;reject<=9;++reject) {
        // Fail each state change or the texture bind and verify rollback.
        for (auto& state : states) state=99;
        calls=drops=0;
        bound=&obj;
        Sampler s;
        CHECK(s.Set(d,slot,tex)==!reject);
        if (!reject) {
            CHECK(bound==tex);
            CHECK(states[D3DSAMP_MAGFILTER]==DWORD(slot==13 ? D3DTEXF_POINT : D3DTEXF_LINEAR));
            CHECK(states[D3DSAMP_MIPFILTER]==DWORD(slot==14 ? D3DTEXF_LINEAR : D3DTEXF_NONE));
        }
        s.Restore(d,slot);
        CHECK(bound==&obj && drops==1);
        for (auto state : states) CHECK(state==99);
    }
}
void Fragment() {
#ifdef TEST_FRAGMENTS
    // Synthetic ps_3_0 with one texld from s6. No stock bytecode in the test.
    DWORD words[]{D3DPS_VERSION(3,0), 0x0200001f,0x98000000,0xa00f0806,
                  0x03000042,0x800f0001,0x80e40000,0xa0e40806,D3DSIO_END};
    DWORD dest[1024+_countof(words)]{};
    CHECK(Join(dest,words,_countof(words),g_sh_glass_still,sizeof g_sh_glass_still));
    CHECK(!Join(dest,words,_countof(words),g_sh_glass_live,sizeof g_sh_glass_live));
    CHECK(Join(dest,words,_countof(words),g_sh_glass_live,sizeof g_sh_glass_live,true));
    words[7]++;
    CHECK(!Join(dest,words,_countof(words),g_sh_glass_live,sizeof g_sh_glass_live,true));
    words[4]=0x07000042;
    CHECK(!Join(dest,words,_countof(words),g_sh_glass_still,sizeof g_sh_glass_still));
#endif
}
void Streaming() {
    alignas(16) char world[0x70]{}, engine[0x460]{}, level[0x60]{}, info[0xD00]{}, part[0x70]{},
        player[0x50]{}, pc[0x310]{}, renderer[0x110]{}, text[80]{};
    void* parts[]{part};
    void* actors[]{info};
    void* players[]{player};
    char* names[]{nullptr,text};
    wcscpy_s((wchar_t*)(text+16),32,L"Edge_Pt2");
    Global<char**>(0x204E7D8)=names;
    Global<int>(0x204E7DC)=2;
    Global<void*>(0x1FFBCA4)=world;
    Global<void*>(0x1FF8B20)=engine;
    At<void*>(world,0x40)=renderer;
    At<void*>(world,0x50)=level;
    At<void*>(engine,0x2BC)=players;
    At<int>(engine,0x2C0)=1;
    At<void*>(player,0x40)=pc;
    At<void*>(pc,0x1C0)=player;
    At<void*>(level,0x3C)=actors;
    At<int>(level,0x40)=1;
    At<int>(info,0x1D0)=0x200;
    At<float>(info,0xC34)=4;
    At<void*>(info,0xBEC)=parts;
    At<int>(info,0xBF0)=At<int>(info,0xBF4)=1;
    At<int>(part,0x3C)=1;
    At<int>(part,0x60)=0x180;
    PreviewGlass("1");
    CHECK(!Request());
    At<int>(part,0x60)|=1;
    At<void*>(info,0xC54)=player;
    CHECK(!(Request()&canCapture));
    At<void*>(part,0x44)=level;
    CHECK(Request()&canCapture);
    At<void*>(info,0xC54)=nullptr;
    CHECK(!(Request()&canCapture));
    At<int>(renderer,0x48)=1;
    At<void*>(renderer,0x44)=world;
    captures=(Render)NoCaptures;
    PreviewGlass("2");
    Tick(.01f);
    Begin(renderer,nullptr);
    CHECK(!photo.site && !mirror);
    At<void*>(renderer,0)=renderer;
    Begin(renderer,nullptr);
    CHECK(photo.site==sites && photo.registered && !mirror && !photo.tried);
    auto liveRequest = Request();
    PreviewGlass("3");
    CHECK((liveRequest & live) && Request() == liveRequest);
    ub::cityReady = true;
    CHECK(!(Request() & live));
    Begin(renderer,nullptr); // still has the previous game-thread request
    CHECK(!photo.registered && !mirror);
    ub::cityReady = false;
    CHECK(Request() == liveRequest);
    mainView=nullptr;
    PreviewGlass("0");
    Tick(.01f);
    Begin(renderer,nullptr);
    CHECK(!mainView && !photo.registered && wanted.load()==disabled);
    PreviewGlass("2");
    Tick(.01f);
    Tick(.01f);
    CHECK((wanted.load() & (live|canCapture))==(live|canCapture));
    At<int>(part,0x44)=0;
    Tick(.01f);
    CHECK(!(wanted.load()&canCapture));
    At<void*>(part,0x44)=level;
    PreviewGlass("1");
    Tick(.01f);
    CHECK((wanted.load() & (live|canCapture))==canCapture);
    At<int>(part,0x60)=0;
    Tick(.01f);
    Begin(renderer,nullptr);
    CHECK(!photo.site && !mainView);
    Global<void*>(0x1FFBCA4)=Global<void*>(0x1FF8B20)=nullptr;
}
}
int main() {
    game::Load();
    auto math=LoadLibraryExW(L"d3dx9_35.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(math);
    Global<FARPROC>(0x1A8BC4C)=GetProcAddress(math,"D3DXMatrixInverse");
    CHECK(Global<FARPROC>(0x1A8BC4C));
    PreviewGlass("0");
    CHECK(Request()==disabled);
    Geometry();
    Samplers();
    Fragment();
    SixViews();
    Streaming();
    FreeLibrary(math);
    puts("glass geometry, shader guards, six capture views, failure and reset passed");
}
