// Still reflections for flat glass. Keep the material's own shading and
// Fresnel term. Never replace an entire shared environment texture.
#include "../core/core.h"
#include "effects.h"
#include "mirrors.h"
#ifndef UNBOUND_OFFLINE_TEST
#include "shaders/glass_bake.h"
#include "shaders/glass_still.h"
#include "shaders/glass_live.h"
#endif
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>

namespace ub {
// Borrowed for the same draw as MirrorPicture.
const RenderTarget* MirrorLighting(int id, RECT& region, SIZE& full, SIZE& mean);
}

namespace {
using ub::At;
using ub::Global;
using ub::Log;

struct Vec {
    float x,y,z;
    Vec operator+(Vec b) const { return {x+b.x, y+b.y, z+b.z}; }
    Vec operator-(Vec b) const { return {x-b.x, y-b.y, z-b.z}; }
    Vec operator*(float b) const { return {x*b, y*b, z*b}; }
    float Dot(Vec b) const { return x*b.x + y*b.y + z*b.z; }
    Vec Cross(Vec b) const { return {y*b.z-z*b.y, z*b.x-x*b.z, x*b.y-y*b.x}; }
    Vec Unit() const { return *this * (1.f / std::sqrt(Dot(*this))); }
};

// S_C_06_02_F section 3 has four planes in a single draw. Only the
// bevel beside the front window is selected here. Heights are measured
// on the accessible floors, not at the midpoint of the building.
struct Site {
    const wchar_t* part;
    Vec origin;
    bool clockwise;
    float height;
    Vec lower, upper; // nearby proxy walls relative to the centre of the window
    Vec Normal() const {
        Vec n = Vec{760.8f,-289.f,0}.Unit();
        return clockwise ? Vec{n.y,-n.x,0} : n;
    }
    Vec Center() const {
        return origin + (clockwise ? Vec{-5639.4f,-2892.5f,height} : Vec{2892.5f,-5639.4f,height});
    }
    Vec Probe() const { return Center() + Normal()*64.f; }
    ub::MirrorPlane Plane() const {
        Vec n = Normal(), c = Center();
        float x = clockwise ? 381.f : 145.f, y = clockwise ? 145.f : 381.f;
        return {{n.x,n.y,0}, n.Dot(c), {c.x-x,c.y-y,origin.z+812}, {c.x+x,c.y+y,origin.z+6885}};
    }
};
constexpr Site sites[] = {
    {L"Edge_Pt2", {-21636,4928,672}, true, 6336, {-9187,-1100,-6600},{1530,7480,14000}},
    {L"Cranes_Roof_Bac2", {31496,-2488,-8}, false, 6120, {-14000,-11800,-6100},{22000,28000,20000}},
    {L"Mall_R2_Bac", {-21760,11272,-1176}, false, 6120, {-5800,-3780,-4900},{6800,4770,8000}},
};
constexpr unsigned side = 1024;
std::atomic<int> mode;
void PreviewGlass(const char* value) {
    mode = std::clamp(atoi(value), 0, 3);
    Log("GlassReflections: preview %d", mode.load());
}

// Game thread. Publish an identity and a site together. The render thread
// never follows a streaming UObject and only uses the matching scene.
std::atomic<uint64_t> wanted;
constexpr unsigned canCapture = 0x100, live = 0x200, disabled = 0x400, streamed = 0x800;
uint64_t Request() {
    int setting = mode.load(std::memory_order_relaxed);
    if (!setting) return disabled;
    void* world = Global<void*>(0x1FFBCA4);
    void* engine = Global<void*>(0x1FF8B20);
    if (!world || !engine || At<int>(engine,0x2C0) != 1) return 0;
    auto scene = At<void*>(world,0x40);
    auto level = At<void*>(world,0x50);
    auto actors = level && At<int>(level,0x40) > 0 ? At<void**>(level,0x3C) : nullptr;
    auto info = actors ? *actors : nullptr;
    if (!scene || !info || !(At<unsigned>(info,0x1D0) & 0x200)) return 0;
    auto parts = At<void**>(info,0xBEC);
    int count = At<int>(info,0xBF0);
    if (!parts || count <= 0 || count > At<int>(info,0xBF4)) return 0;
    // Cache the name comparison once per streaming descriptor.
    static struct { int name; unsigned id; } cache[256];
    unsigned id = 0;
    bool complete = true;
    for (int i=0; i<count; ++i) if (parts[i]) {
        auto part = parts[i];
        unsigned flags = At<unsigned>(part,0x60);
        if (((flags & 0x180) && !At<void*>(part,0x44)) || (flags & 0x101) == 0x100) complete = false;
        if (!(flags & 1)) continue;
        int name = At<int>(part,0x3C);
        if (name <= 0 || name >= Global<int>(0x204E7DC)) continue;
        auto& entry = cache[name & 255];
        if (entry.name != name) {
            auto text = Global<char**>(0x204E7D8)[name];
            entry = {name,0};
            if (text) for (unsigned j=0; j<_countof(sites); ++j)
                if (!_wcsicmp((wchar_t*)(text+0x10), sites[j].part)) entry.id = j+1;
        }
        if (entry.id) id = entry.id;
    }
    if (!id) return 0;
    auto players = At<void**>(engine,0x2BC);
    auto pc = players && *players ? At<void*>(*players,0x40) : nullptr;
    bool loading = (At<unsigned>(engine,0x454) & 1) || (At<unsigned>(info,0x1D0) & 0x182000) ||
                   !pc || At<unsigned char>(pc,0x2FD) || !At<void*>(pc,0x1C0) || At<void*>(info,0xC54);
    // The render thread can see the first unblocked tick in place of the
    // loading tick. The initial transition still covers this interval.
    bool startup = At<float>(info,0xC34) < .1f;
    return uint64_t(uintptr_t(scene))<<32 | id | (complete ? streamed : 0) |
           (complete && (loading || startup) ? canCapture : 0) |
           (setting == 2 || (setting == 3 && !ub::cityReady.load(std::memory_order_relaxed)) ? live : 0);
}
void Tick(float) {
    auto request = Request();
    auto previous = wanted.load(std::memory_order_relaxed);
    // Original may have been selected throughout loading. Permit a single
    // cold capture when the player enables glass on an already loaded site.
    // Keep permission across ticks until the render thread sees the request.
    static uint64_t previewSite;
    auto key = request & 0xFFFFFFFF000000FFull;
    if (previous==disabled) previewSite = key;
    if (previewSite!=key) previewSite = 0;
    if ((request & streamed) && previewSite) request |= canCapture;
    if (request != previous) wanted.store(request,std::memory_order_release);
}

// Render thread only, inside CE4850. The normal view and every other
// capture keep the game's own view, visibility arrays and resolve path.
struct Matrix { float m[4][4]; };
Matrix FaceView(unsigned face, Vec pos) {
    constexpr Vec axes[] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    Vec f = axes[face], u = face==2 ? axes[5] : face==3 ? axes[4] : axes[2];
    Vec r = u.Cross(f);
    return {{{r.x,u.x,f.x,0}, {r.y,u.y,f.y,0}, {r.z,u.z,f.z,0}, {-pos.Dot(r),-pos.Dot(u),-pos.Dot(f),1}}};
}
constexpr Matrix projection = {{{1,0,0,0}, {0,1,0,0}, {0,0,1,1}, {0,0,-10,0}}};
struct Capture {
    void* target;
    void* drawing;
    bool seen;
};
Capture capture{};
using Render = void(__thiscall*)(void*);
using Depth = unsigned(__thiscall*)(void*,unsigned,unsigned);
unsigned __fastcall PrePass(void* renderer, void*, unsigned group, unsigned pass) {
    if (renderer == capture.drawing) {
        // Private FViewInfo arrays of borrowed dynamic primitive and decal
        // pointers built by InitViews. Static draw lists stay intact.
        auto v = At<void*>(renderer,0x44);
        At<int>(v,0x2EC) = At<int>(v,0x2F8) = 0;
        capture.seen = true;
    }
    return ((Depth)0xCE55A0)(renderer,group,pass);
}
void __fastcall DrawFace(void* renderer, void*) {
    if (!capture.target || At<void*>(renderer,0x10) != capture.target)
        return ((Render)0xCE6C80)(renderer);
    if (At<unsigned>(renderer,0x48) != 1 || At<unsigned>(renderer,0xA0) != side ||
        At<unsigned>(renderer,0xA4) != side || !At<void*>(renderer,0x44)) return;
    const void* previous = ub::enlargedMirrorRenderer;
    ub::enlargedMirrorRenderer = capture.drawing = renderer;
    At<int>(renderer,0x3C) = 0; // keep linear SceneColor, no RenderFinish gamma conversion
    ((Render)0xCE6C80)(renderer);
    capture.drawing = nullptr;
    ub::enlargedMirrorRenderer = previous;
}

bool RenderFace(void* main, Vec center, unsigned face, IDirect3DDevice9* d, IDirect3DSurface9* out) {
    // A one-shot 2D capture, using the engine's own view construction,
    // culling, materials and lighting. The target borrows the scene surface
    // for the stock resolve immediately after the nested renderer returns.
    alignas(16) char owner[0xD8]{}, resource[0x64]{}, probe[0xC4]{};
    At<uintptr_t>(owner,0) = 0x1C89188;
    At<void*>(owner,0xB4) = resource;
    At<unsigned>(owner,0xBC) = At<unsigned>(owner,0xC0) = side;
    At<unsigned char>(owner,0xC4) = 10; // PF_FloatRGBA
    ((void(__thiscall*)(void*,void*))0xE7F4D0)(resource,owner);
    At<unsigned>(resource,0x10) |= 1;
    At<void*>(resource,0x34) = Global<void*>(0x1FFCC5C);
    // LitNoShadows without skeletal meshes, decals or translucency.
    uint64_t flags = 0x040033C213003000ull;
    float clear[4]{};
    auto view = FaceView(face,center);
    using Init = void(__thiscall*)(void*,void*,void*,uint64_t*,float*,float,void*,void*,int,float,float,const Matrix*,const Matrix*);
    ((Init)0xF979F0)(probe,nullptr,owner,&flags,clear,0,nullptr,nullptr,0,0,0,&view,&projection);
    capture = {resource+0x30,nullptr,false};
    ((void(__thiscall*)(void*,void*))0xF9B0B0)(probe,main);
    bool seen = capture.seen;
    capture = {};
    auto ref = Global<char*>(0x1FFCC58);
    auto texture = ref ? *(IDirect3DTexture9**)(ref-4) : nullptr;
    IDirect3DSurface9* source = nullptr;
    if (!seen || !out || !texture || FAILED(texture->GetSurfaceLevel(0,&source))) return false;
    RECT area{0,0,side,side};
    HRESULT hr = d->StretchRect(source,&area,out,nullptr,D3DTEXF_NONE);
    source->Release();
    return SUCCEEDED(hr);
}

IDirect3DCubeTexture9* NewCube(IDirect3DDevice9* d, D3DFORMAT format) {
    IDirect3DCubeTexture9* cube = nullptr;
    HRESULT hr = d->CreateCubeTexture(side,0,D3DUSAGE_RENDERTARGET|D3DUSAGE_AUTOGENMIPMAP,
                                      format,D3DPOOL_DEFAULT,&cube,nullptr);
    if (hr != D3D_OK || !cube || FAILED(cube->SetAutoGenFilterType(D3DTEXF_LINEAR))) {
        if (cube) cube->Release();
        return nullptr;
    }
    return cube;
}

// Evaluate the two samples and contrast curve at load. Keep one compact
// linear texture, with its own mip chain, for the material to filter.
bool Bake(IDirect3DDevice9* d, IDirect3DCubeTexture9* source, IDirect3DCubeTexture9* result) {
    IDirect3DPixelShader9* ps = nullptr;
    if (FAILED(d->CreatePixelShader((const DWORD*)g_sh_glass_bake,&ps))) return false;
    ub::DeviceStateGuard state;
    state.Begin(d,1,2,3);
    ub::SetSampler(d,0,source,true);
    bool ok = SUCCEEDED(d->SetSamplerState(0,D3DSAMP_MIPFILTER,D3DTEXF_POINT));
    for (unsigned i=0; i<6 && ok; ++i) {
        IDirect3DSurface9* face = nullptr;
        if (FAILED(result->GetCubeMapSurface(D3DCUBEMAP_FACES(i),0,&face))) { ok = false; break; }
        auto view = FaceView(i,{});
        float basis[3][4]{};
        for (int j=0;j<3;++j) for (int k=0;k<3;++k) basis[j][k] = view.m[k][j];
        // SetRenderTarget sets a viewport covering the entire face.
        ok = SUCCEEDED(d->SetRenderTarget(0,face)) &&
             SUCCEEDED(d->SetPixelShaderConstantF(0,basis[0],3)) &&
             ub::DrawFullscreen(d,side,side,0,0,1,1,ps);
        face->Release();
    }
    ps->Release();
    return ok;
}

IDirect3DCubeTexture9* Photograph(void* main, const Site& site, IDirect3DDevice9* d) {
    if (Global<UINT>(0x1FFCC1C)<side || Global<UINT>(0x1FFCC20)<side || !Global<void*>(0x1FFCC5C)) return nullptr;
    auto cube = NewCube(d,D3DFMT_A16B16G16R16F);
    if (!cube) return nullptr;
    int previous = Global<int>(0x1FFD9EC);
    Global<int>(0x1FFD9EC) = 0; // same capture scope as CE4850
    bool ok = true;
    // The probe's final resolve can swap the two SceneColor handles. Keep
    // the resolves paired even if fetching or copying a face fails. Never
    // install a partial result.
    for (unsigned i=0; i<6; ++i) {
        IDirect3DSurface9* face = nullptr;
        if (FAILED(cube->GetCubeMapSurface(D3DCUBEMAP_FACES(i),0,&face))) face = nullptr;
        if (!RenderFace(main,site.Probe(),i,d,face)) ok = false;
        if (face) face->Release();
    }
    Global<int>(0x1FFD9EC) = previous;
    if (!ok) { cube->Release(); return nullptr; }
    cube->GenerateMipSubLevels();
    auto result = NewCube(d,D3DFMT_A8R8G8B8);
    ok = result && Bake(d,cube,result);
    cube->Release();
    if (!result) return nullptr;
    if (!ok) { result->Release(); return nullptr; }
    result->GenerateMipSubLevels();
    return result;
}

// Keep the actual material program, including its lightmaps, glass mask,
// fog and depth output. Insert our compiled SM3 fragment after its only
// environment lookup. The untouched shader stays bound for all other draws.
struct Program {
    IDirect3DPixelShader9 *stock = nullptr, *still = nullptr, *dynamic = nullptr;
    IDirect3DVertexShader9* vertex = nullptr;
    IDirect3DPixelShader9* rejectedPS = nullptr;
    IDirect3DVertexShader9* rejectedVS = nullptr;
    void ClearRejected() {
        if (rejectedPS) rejectedPS->Release();
        if (rejectedVS) rejectedVS->Release();
        rejectedPS = nullptr;
        rejectedVS = nullptr;
    }
    bool Reject(IDirect3DVertexShader9* vs, IDirect3DPixelShader9* ps, unsigned v, unsigned p) {
        if (!rejectedPS) Log("GlassReflections: unsupported facade shaders %08X/%08X, keeping original",v,p);
        ClearRejected();
        vs->AddRef();
        ps->AddRef();
        rejectedVS = vs;
        rejectedPS = ps;
        return false;
    }
    void Release() {
        ClearRejected();
        if (stock) stock->Release();
        if (vertex) vertex->Release();
        if (still) still->Release();
        if (dynamic) dynamic->Release();
        *this = {};
    }
};
Program program;

unsigned Hash(const void* data, unsigned bytes) {
    unsigned h = 2166136261u;
    auto p = static_cast<const unsigned char*>(data);
    while (bytes--) h = (h ^ *p++) * 16777619u;
    return h;
}
template<class T> unsigned Inspect(T* shader, DWORD (&words)[4096], UINT& bytes) {
    if (!shader || FAILED(shader->GetFunction(nullptr,&bytes)) || bytes>sizeof words ||
        bytes<12 || bytes%4 || FAILED(shader->GetFunction(words,&bytes)) ||
        words[bytes/4-1]!=D3DSIO_END) return 0;
    return Hash(words,bytes);
}
constexpr DWORD regType = D3DSP_REGTYPE_MASK | D3DSP_REGTYPE_MASK2;
constexpr DWORD regBits = regType | D3DSP_REGNUM_MASK;
constexpr DWORD Reg(unsigned type, unsigned index = 0) {
    return ((type << D3DSP_REGTYPE_SHIFT) & D3DSP_REGTYPE_MASK) |
           ((type << D3DSP_REGTYPE_SHIFT2) & D3DSP_REGTYPE_MASK2) | index;
}
UINT Length(DWORD token) {
    if ((token & D3DSI_OPCODE_MASK) == D3DSIO_COMMENT) return 1 + (token >> 16);
    return 1 + ((token & D3DSI_INSTLENGTH_MASK) >> D3DSI_INSTLENGTH_SHIFT);
}

// The fragment's only varying is the existing texld result. Relocate its
// scratch registers and literals into the ranges unused by this permutation.
bool Join(DWORD* dest, const DWORD* stock, UINT n, const BYTE* code, UINT size, bool dynamic=false) {
    if (n < 4 || n > 4096 || size < 12 || size % 4 || size > 4096 ||
        stock[0] != D3DPS_VERSION(3,0) || stock[n-1] != D3DSIO_END) return false;
    DWORD fragment[1024];
    memcpy(fragment,code,size);
    UINT count = size/4;
    if (fragment[0]!=stock[0] || fragment[count-1]!=D3DSIO_END) return false;
    UINT declare = 0, sample = 0;
    for (UINT i=1; i<n-1;) {
        DWORD op = stock[i] & D3DSI_OPCODE_MASK;
        UINT length = Length(stock[i]);
        if (length > n-1-i) return false;
        if (op==D3DSIO_DCL && !declare) declare = i;
        if (op==D3DSIO_TEX && length==4 && (stock[i+3]&regBits)==Reg(D3DSPR_SAMPLER,6)) {
            if (sample || (stock[i+1]&regType)!=Reg(D3DSPR_TEMP)) return false;
            sample = i+4;
        }
        i+=length;
    }
    if (!declare || sample<=declare) return false;
    DWORD result = stock[sample-3] & D3DSP_REGNUM_MASK;
    // dest has space for n + count DWORDs. Neither compiler output is modified.
    dest = std::copy_n(stock,declare,dest);
    bool body = false;
    for (UINT i=1; i<count-1;) {
        DWORD op = fragment[i]&D3DSI_OPCODE_MASK;
        UINT length = Length(fragment[i]);
        if (length > count-1-i) return false;
        if (op == D3DSIO_DEF && length==6 && !body) {
            if ((fragment[i+1]&D3DSP_REGNUM_MASK)>=16) return false;
            fragment[i+1] += 48;
            dest = std::copy_n(fragment+i,length,dest);
        } else if (op == D3DSIO_DCL && length==3 && !body) {
            if ((fragment[i+2]&regBits)!=Reg(D3DSPR_INPUT))
                dest = std::copy_n(fragment+i,length,dest);
        } else if (op != D3DSIO_COMMENT) {
            if (!body) { dest=std::copy(stock+declare,stock+sample,dest); body=true; }
            *dest++ = fragment[i];
            for (UINT j=1;j<length;++j) {
                DWORD operand = fragment[i+j], number = operand & D3DSP_REGNUM_MASK;
                switch (operand & regType) {
                case Reg(D3DSPR_TEMP):
                    if (number>=16) return false;
                    operand+=16;
                    break;
                case Reg(D3DSPR_CONST):
                    if (number<16) operand+=48;
                    else if (number<32 || number>(dynamic ? 42u : 38u)) return false;
                    break;
                case Reg(D3DSPR_INPUT):
                case Reg(D3DSPR_COLOROUT):
                    if (number) return false;
                    operand = (operand & ~regBits) | result;
                    break;
                case Reg(D3DSPR_MISCTYPE): if (number!=D3DSMO_POSITION) return false; break;
                case Reg(D3DSPR_SAMPLER):
                    if (number!=14 && !(dynamic && (number==12 || number==13))) return false;
                    break;
                default: return false;
                }
                *dest++ = operand;
            }
        }
        i+=length;
    }
    if (!body) return false;
    std::copy(stock+sample,stock+n,dest);
    return true;
}
bool Prepare(IDirect3DDevice9* d, IDirect3DVertexShader9* vs, IDirect3DPixelShader9* ps) {
    if (program.vertex==vs && program.stock==ps) return true;
    if (program.rejectedVS==vs && program.rejectedPS==ps) return false;
    DWORD code[4096], joined[4096+1024];
    UINT size = 0;
    unsigned v = Inspect(vs,code,size), p = Inspect(ps,code,size);
    IDirect3DPixelShader9* shader = nullptr;
    if (v!=0x3773aaf5 || p!=0xbaa95438 ||
        !Join(joined,code,size/4,g_sh_glass_still,sizeof g_sh_glass_still) ||
        FAILED(d->CreatePixelShader(joined,&shader))) return program.Reject(vs,ps,v,p);
    program.Release();
    vs->AddRef();
    ps->AddRef();
    program = {ps,shader,nullptr,vs};
    if (Join(joined,code,size/4,g_sh_glass_live,sizeof g_sh_glass_live,true))
        d->CreatePixelShader(joined,&program.dynamic);
    Log("GlassReflections: verified facade shader");
    return true;
}

struct Store {
    void* scene = nullptr;
    const Site* site = nullptr;
    IDirect3DCubeTexture9* cube = nullptr;
    bool tried = false;
    bool recovering = false;
    int mirror = -1;
    bool registered = false;
    void Unregister() {
        if (registered) ub::ClearMirrors();
        mirror = -1;
        registered = false;
    }
};
Store photo;
void Forget() {
    program.Release();
    if (photo.cube && photo.cube->Release()) Log("GlassReflections: still has an outstanding reference");
    photo.Unregister();
    photo = {};
}

Render captures;
void* mainView;
IDirect3DTexture9* mirror;
void Reset() {
    // ReleaseDynamicRHI and IDirect3DDevice9::Reset can both notify us
    // before the next draw. Keep one retry for this scene and site only.
    Store retry;
    if (photo.cube || photo.recovering) {
        retry.scene = photo.scene;
        retry.site = photo.site;
        retry.recovering = true;
    }
    if (photo.cube) Log("GlassReflections: releasing photo for device reset");
    Forget();
    photo = retry;
    mainView = nullptr;
    mirror = nullptr;
}
void __fastcall Begin(void* renderer, void*) {
    if (ub::beforeCaptures) ub::beforeCaptures(renderer);
    captures(renderer);
    auto request = wanted.load(std::memory_order_acquire);
    // The game thread may have requested this picture before the city became ready.
    if ((request & live) && ub::cityReady.load(std::memory_order_relaxed) && mode == 3) request &= ~live;
    auto scene = At<void*>(renderer,0);
    // Switching back and forth in the menu should never render six views
    // again. Keep a warm still until this scene leaves or the device resets.
    if (request==disabled || !request) {
        if (photo.site && (request!=disabled || photo.scene!=scene || photo.recovering)) Forget();
        else if (photo.registered) photo.Unregister();
        return;
    }
    unsigned index = unsigned(request) & 255;
    const Site* site = index && (request>>32)==uintptr_t(scene) ? &sites[index-1] : nullptr;
    if (photo.site != site || photo.scene != scene) {
        Forget();
        if (!site) return;
        photo.scene = scene;
        photo.site = site;
        Log("GlassReflections: %ls t=%f request=%x",site->part,At<float>(renderer,0x20),unsigned(request));
    }
    if (!site || At<int>(renderer,0x48) != 1 || !At<void*>(renderer,0x44)) return;
    if (bool(request & live) != photo.registered) {
        if (request & live) {
            photo.registered = true;
            photo.mirror = ub::AddMirror(site->Plane());
        } else photo.Unregister();
    }
    if (!photo.tried && (request & canCapture || photo.recovering)) {
        void* rhi = Global<void*>(0x1FF8AF0);
        auto d = rhi ? At<IDirect3DDevice9*>(rhi,0x10) : nullptr;
        if (!d) return;
        photo.recovering = false;
        photo.tried = true;
        double start = ub::Now();
        photo.cube = Photograph(renderer,*site,d);
        Log("GlassReflections: %ls %s at level %.3f s, %.3f ms CPU",site->part,
            photo.cube ? "six faces" : "capture unavailable", At<float>(renderer,0x20), (ub::Now()-start)*1000);
    }
    mirror = photo.mirror >= 0 ? ub::MirrorPicture(photo.mirror) : nullptr;
    mainView = At<void*>(renderer,0x44);
}
void __fastcall End(void* renderer, void*) {
    mainView = nullptr;
    mirror = nullptr;
    ((Render)0xCE7F70)(renderer);
}

struct Row { Vec xyz; float w; };
bool Parameters(Row* c, const Site& site, void* v) {
    float x = float(At<int>(v,0x34)), y = float(At<int>(v,0x38));
    float w = float(At<int>(v,0x3C)), h = float(At<int>(v,0x40));
    auto& proj = At<Matrix>(v,0x90).m;
    if (!(w>=1 && h>=1 && proj[0][0]>0 && proj[1][1]>0 && proj[3][3]==0)) return false;
    auto& m = At<Matrix>(v,0x50).m;
    Vec right{m[0][0],m[1][0],m[2][0]}, up{m[0][1],m[1][1],m[2][1]}, forward{m[0][2],m[1][2],m[2][2]};
    Vec eye = At<Vec>(v,0x1D0) - site.Center(), normal = site.Normal();
    float distance = eye.Dot(normal);
    if (!(distance>0)) return false;
    Vec dx = right*(2.f/(w*proj[0][0])), dy = up*(-2.f/(h*proj[1][1]));
    c[0] = {eye,distance};
    c[1] = {normal,407};
    const Vec centre = site.Center();
    c[2] = {dx,centre.x};
    c[3] = {dy,centre.y};
    c[4] = {forward + dx*(.5f-x-w*.5f*(1+proj[2][0])) + dy*(.5f-y-h*.5f*(1-proj[2][1])),centre.z};
    c[5] = {site.lower,1.f/dx.Dot(dx)};
    c[6] = {site.upper,1.f/dy.Dot(dy)};
    return true;
}

IDirect3DTexture9* LiveParameters(Row* c, void* v) {
    RECT region;
    SIZE full, mean;
    auto broad = ub::MirrorLighting(photo.mirror,region,full,mean);
    if (!broad) return nullptr;
    // Map main viewport pixel centres to the packed crop. Clamp taps to
    // the last drawn texel of each view to exclude the previous frame.
    float x = float(At<int>(v,0x34)), y = float(At<int>(v,0x38));
    float w = float(At<int>(v,0x3C)), h = float(At<int>(v,0x40));
    float width = float(ub::extraMirrorWidth), height = float(ub::extraMirrorHeight);
    float rx = width/(region.right-region.left), ry = height/(region.bottom-region.top);
    float sx = rx*full.cx/w, sy = ry*full.cy/h;
    c[7] = {{sx,sy,(.5f-x)*sx-region.left*rx-.5f},(.5f-y)*sy-region.top*ry-.5f};
    c[8] = {{1.f/full.cx,1.f/full.cy,width-1},height-1};
    c[9] = {{.5f/broad->w,.5f/broad->h,(mean.cx-.5f)/broad->w},(mean.cy-.5f)/broad->h};
    c[10] = {{mean.cx/(width*broad->w),mean.cy/(height*broad->h),photo.cube ? 1.f : 0.f},ub::MirrorWeight(photo.mirror)};
    return broad->tex;
}

struct Sampler {
    IDirect3DBaseTexture9* old = nullptr;
    static constexpr D3DSAMPLERSTATETYPE keys[] = {D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER,D3DSAMP_MIPFILTER,
        D3DSAMP_SRGBTEXTURE,D3DSAMP_ADDRESSU,D3DSAMP_ADDRESSV,D3DSAMP_MIPMAPLODBIAS,D3DSAMP_MAXMIPLEVEL};
    DWORD saved[_countof(keys)];
    unsigned changed = 0;
    bool bound = false;
    bool Set(IDirect3DDevice9* d, DWORD slot, IDirect3DBaseTexture9* tex) {
        DWORD filter = slot==13 ? D3DTEXF_POINT : D3DTEXF_LINEAR;
        DWORD mip = slot==14 ? D3DTEXF_LINEAR : D3DTEXF_NONE;
        DWORD values[] = {filter,filter,mip,FALSE,
                          D3DTADDRESS_CLAMP,D3DTADDRESS_CLAMP,0,0};
        if (FAILED(d->GetTexture(slot,&old))) return false;
        for (unsigned i=0;i<_countof(keys);++i) {
            if (FAILED(d->GetSamplerState(slot,keys[i],&saved[i]))) return false;
            if (saved[i]==values[i]) continue;
            if (FAILED(d->SetSamplerState(slot,keys[i],values[i]))) return false;
            changed |= 1u<<i;
        }
        bound = SUCCEEDED(d->SetTexture(slot,tex));
        return bound;
    }
    void Restore(IDirect3DDevice9* d, DWORD slot) {
        if (bound) d->SetTexture(slot,old);
        for (unsigned i=0;i<_countof(keys);++i)
            if (changed & (1u<<i)) d->SetSamplerState(slot,keys[i],saved[i]);
        if (old) old->Release();
    }
};

struct Binding {
    IDirect3DDevice9* d;
    IDirect3DPixelShader9* ps = nullptr;
    IDirect3DVertexShader9* vs = nullptr;
    Sampler still, current, mean;
    Row constants[11];
    UINT rows = 0;
    bool changed = false;
    explicit Binding(IDirect3DDevice9* dev) : d(dev) {}
    void Apply() {
        auto& site = *photo.site;
        Row transform[4];
        if (!d || FAILED(d->GetVertexShaderConstantF(5,&transform[0].xyz.x,4))) return;
        Vec delta = transform[3].xyz - site.origin;
        Vec x = transform[0].xyz - (site.clockwise ? Vec{0,-1,0} : Vec{1,0,0});
        Vec y = transform[1].xyz - (site.clockwise ? Vec{1,0,0} : Vec{0,1,0});
        Vec z = transform[2].xyz - Vec{0,0,1};
        if (!(delta.Dot(delta)<1 && transform[3].w==1 && x.Dot(x)+y.Dot(y)+z.Dot(z)<.000001f)) return;
        if (FAILED(d->GetPixelShader(&ps)) || !ps || FAILED(d->GetVertexShader(&vs)) || !vs ||
            !Prepare(d,vs,ps)) return;
        Row data[11];
        if (!Parameters(data,site,mainView)) return;
        auto broad = mirror && program.dynamic ? LiveParameters(data,mainView) : nullptr;
        rows = broad ? 11 : 7;
        if ((!broad && !photo.cube) || FAILED(d->GetPixelShaderConstantF(32,&constants[0].xyz.x,rows))) return;
        changed = true;
        if (!still.Set(d,14,photo.cube) ||
            (broad && (!current.Set(d,13,mirror) || !mean.Set(d,12,broad))) ||
            FAILED(d->SetPixelShaderConstantF(32,&data[0].xyz.x,rows)) ||
            FAILED(d->SetPixelShader(broad ? program.dynamic : program.still))) Restore();
    }
    void Restore() {
        if (changed) {
            changed = false;
            d->SetPixelShader(ps);
            d->SetPixelShaderConstantF(32,&constants[0].xyz.x,rows);
            still.Restore(d,14);
            if (rows==11) {
                current.Restore(d,13);
                mean.Restore(d,12);
            }
        }
    }
    ~Binding() {
        Restore();
        if (vs) vs->Release();
        if (ps) ps->Release();
    }
};
using DrawFn = void(__thiscall*)(void*,void*,unsigned,int,unsigned,unsigned,unsigned,unsigned);
DrawFn original;
void __fastcall Draw(void* rhi,void*,void* ib,unsigned type,int base,unsigned min,unsigned nv,unsigned first,unsigned count) {
    if (first!=4818 || count!=128 || !mainView || min!=121 || nv!=1431 || (!photo.cube && !mirror) || ub::cityShown)
        return original(rhi,ib,type,base,min,nv,first,count);
    Binding bind(At<IDirect3DDevice9*>(rhi,0x10));
    bind.Apply();
    original(rhi,ib,type,base,min,nv,first,count);
}

bool Early() {
    if (!ub::CfgBool("Modules","GraphicsEffects",true)) return false;
    return ub::PatchCall(0xCE8129,0xCE7F70,(void*)End,"glass main view end") &&
           ub::PatchCall(0xF9B30D,0xCE6C80,(void*)DrawFace,"glass face renderer") &&
           ub::PatchCall(0xCE6DFC,0xCE55A0,(void*)PrePass,"glass static capture") &&
           ub::HookFn(0x18BABC0,(void*)Draw,(void**)&original,"\x8B\x44\x24\x04\x85\xC0",6,"glass section") &&
           ub::HookFn(0xCE4850,(void*)Begin,(void**)&captures,"\x6A\xFF\x68\x58\xBA\x98\x01",7,"glass main view");
}
void Ready() {
    mode = std::clamp(ub::CfgInt("Graphics","GlassReflections",1),0,3);
    ub::RegisterMenuSetting("Graphics","GlassReflections",PreviewGlass);
    ub::RegisterEffect({nullptr,nullptr,nullptr,nullptr,Reset});
}
} // namespace
UB_MODULE(glassReflections,"GlassReflections",Early,Ready,nullptr,Tick);
