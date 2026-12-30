// Offline story photos. Only the viewport sees the borrowed camera.
// The game thread owns the session. Present owns the strip and the readback.
// One worker owns a copy of the pixels until both files are closed.
#include "../core/paths.h"
#include "../core/script.h"
#include "../core/step_hooks.h"
#include "../render/device_method.h"
#include "overlay_style.h"
#include "offline.h"
#include "../input/shortcuts.h"
#define NO_SHDOCVW_GUIDS
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"shlwapi.lib")
#pragma comment(lib,"windowscodecs.lib")
#pragma comment(lib,"uuid.lib")
#pragma comment(lib,"gdi32.lib")

namespace {
using Microsoft::WRL::ComPtr;
using ub::At;
using ub::Global;
using ub::paths::Path;
using namespace ub::viewport;
float (*paperWhite)();
char folder[3 * ub::paths::capacity];

struct Shot {
    UINT w, h;
    D3DFORMAT format;
    float white;
    SYSTEMTIME time;
    std::unique_ptr<BYTE[]> pixels;
} shot;
enum Status { Idle, Requested, Writing, Saved, PngOnly, Failed };
std::atomic<Status> status;
std::atomic<unsigned> strip;
std::atomic<bool> reset;

// The FP16 back buffer contains extended sRGB, not linear scRGB.
// Preserve hue by applying one smooth shoulder to the brightest linear
// component. Below the knee the PNG is identical to SDR.
float Linear(WORD half) {
    if (half >= 0x7C00) return 0; // negative, NaN or infinity
    int e = half >> 10;
    float s = std::ldexp(float((half & 1023) + (e ? 1024 : 0)), (e ? e : 1) - 25);
    return s <= .04045f ? s / 12.92f : std::pow((s + .055f) / 1.055f, 2.4f);
}
float Shoulder(float peak) {
    constexpr float knee = .65f;
    if (peak <= knee) return 1;
    return (knee + (1-knee)*(peak-knee)/(peak+1-2*knee)) / peak;
}
BYTE Srgb(float linear) {
    float s = linear <= .0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1/2.4f) - .055f;
    return BYTE(std::min(s,1.f)*255 + .5f);
}
void Convert(const Shot& s, UINT y, BYTE* row, bool xr) {
    const BYTE* src = s.pixels.get() + size_t(y)*s.w*panel::PixelSize(s.format);
    if (s.format == D3DFMT_A16B16G16R16F) {
        auto p = (const WORD*)src;
        for (UINT x=0; x<s.w; ++x, p+=4) {
            float r=Linear(p[0]), g=Linear(p[1]), b=Linear(p[2]);
            if (xr) {
                float k=s.white/80;
                auto out=(float*)row;
                out[0]=r*k; out[1]=g*k; out[2]=b*k; out[3]=1;
                row+=16;
            } else {
                float k=s.white ? Shoulder(std::max({r,g,b})) : 1;
                *row++=Srgb(b*k); *row++=Srgb(g*k); *row++=Srgb(r*k);
            }
        }
        return;
    }
    auto ten=[](unsigned v) { return BYTE(((v & 1023)*255+511)/1023); };
    for (UINT x=0; x<s.w; ++x, src+=4, row+=3) {
        unsigned v=*(const unsigned*)src;
        if (s.format==D3DFMT_A2R10G10B10 || s.format==D3DFMT_A2B10G10R10) {
            row[0]=ten(v); row[1]=ten(v>>10); row[2]=ten(v>>20);
            if (s.format==D3DFMT_A2B10G10R10) std::swap(row[0],row[2]);
        } else memcpy(row,src,3);
    }
}

bool Directory(Path& dir) {
    Path base;
    if (*folder) {
        if (!ub::paths::Wide(base,folder) || PathIsRelativeW(base)) return false;
    } else {
        PWSTR pictures=nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_Pictures,KF_FLAG_CREATE,nullptr,&pictures))) return false;
        int n=_snwprintf_s(base,_TRUNCATE,L"%ls\\Mirrors Edge Unbound",pictures);
        CoTaskMemFree(pictures);
        if (n<0) return false;
    }
    if (!ub::paths::Full(dir,base) || wcslen(dir)+64>=_countof(dir)) return false;
    return CreateDirectoryW(dir,nullptr) || GetLastError()==ERROR_ALREADY_EXISTS;
}
bool Encode(IWICImagingFactory* factory, IStream* file, const Shot& s, bool xr) {
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    GUID wanted=xr ? GUID_WICPixelFormat128bppRGBFloat : GUID_WICPixelFormat24bppBGR, fmt=wanted;
    UINT stride=s.w*(xr ? 16 : 3);
    std::unique_ptr<BYTE[]> row(new(std::nothrow) BYTE[stride]);
    if (!row || FAILED(factory->CreateEncoder(xr ? GUID_ContainerFormatWmp : GUID_ContainerFormatPng,nullptr,&enc)) ||
        FAILED(enc->Initialize(file,WICBitmapEncoderNoCache)) || FAILED(enc->CreateNewFrame(&frame,nullptr)) ||
        FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize(s.w,s.h)) ||
        FAILED(frame->SetPixelFormat(&fmt)) || fmt!=wanted) return false;
    for (UINT y=0; y<s.h; ++y) {
        Convert(s,y,row.get(),xr);
        if (FAILED(frame->WritePixels(1,stride,stride,row.get()))) return false;
    }
    return SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit()) && SUCCEEDED(file->Commit(STGC_DEFAULT));
}
Status Save(const Shot& s) {
    ComPtr<IWICImagingFactory> factory;
    Path dir, path;
    if (!Directory(dir) || FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                                                  IID_PPV_ARGS(&factory)))) return Failed;
    auto t=s.time;
    for (int id=0; id<1000; ++id) {
        for (int i=0; i<(s.white ? 2 : 1); ++i) {
            swprintf_s(path,L"%ls\\ME-%04u%02u%02u-%02u%02u%02u-%03u-%03d.%ls",dir,
                t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,id,i ? L"jxr" : L"png");
            ComPtr<IStream> file;
            HRESULT hr=SHCreateStreamOnFileEx(path,STGM_WRITE|STGM_SHARE_EXCLUSIVE|STGM_FAILIFTHERE,
                                              FILE_ATTRIBUTE_NORMAL,TRUE,nullptr,&file);
            if (FAILED(hr)) {
                if (i) return PngOnly;
                if (hr==STG_E_FILEALREADYEXISTS || hr==HRESULT_FROM_WIN32(ERROR_FILE_EXISTS) ||
                    hr==HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) break;
                return Failed;
            }
            bool ok=Encode(factory.Get(),file.Get(),s,i!=0);
            file.Reset();
            if (!ok) { DeleteFileW(path); return i ? PngOnly : Failed; }
            ub::Log("Photo: saved %s (%ux%u, format %u, white %.0f)",ub::paths::Utf8(path).text,s.w,s.h,s.format,s.white);
            if (i || !s.white) return Saved;
        }
    }
    return Failed;
}
DWORD WINAPI WritePhoto(void*) {
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    Status result=Failed;
    if (SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) {
        result=Save(shot);
        CoUninitialize();
    }
    shot.pixels.reset();
    if (result!=Saved) ub::Log("Photo: %s failed, check the folder, permissions and free space",result==Failed?"PNG":"JPEG XR");
    status.store(result);
    return 0;
}
bool Capture(IDirect3DDevice9* d, IDirect3DSurface9* bb, D3DSURFACE_DESC q) {
    UINT bytes=panel::PixelSize(q.Format);
    if (!bytes || !q.Width || !q.Height || uint64_t(q.Width)*q.Height*bytes > (128u<<20)) return false;
    ComPtr<IDirect3DSurface9> flat, mem;
    if (q.MultiSampleType!=D3DMULTISAMPLE_NONE) {
        if (FAILED(d->CreateRenderTarget(q.Width,q.Height,q.Format,D3DMULTISAMPLE_NONE,0,FALSE,&flat,nullptr)) ||
            FAILED(d->StretchRect(bb,nullptr,flat.Get(),nullptr,D3DTEXF_NONE))) return false;
        bb=flat.Get();
    }
    UINT stride=q.Width*bytes;
    std::unique_ptr<BYTE[]> copy(new(std::nothrow) BYTE[stride*q.Height]);
    D3DLOCKED_RECT lock{};
    if (!copy || FAILED(d->CreateOffscreenPlainSurface(q.Width,q.Height,q.Format,D3DPOOL_SYSTEMMEM,&mem,nullptr)) ||
        FAILED(d->GetRenderTargetData(bb,mem.Get())) || FAILED(mem->LockRect(&lock,nullptr,D3DLOCK_READONLY))) return false;
    for (UINT y=0; y<q.Height; ++y) memcpy(copy.get()+y*stride,(BYTE*)lock.pBits+y*lock.Pitch,stride);
    mem->UnlockRect();
    float white=q.Format==D3DFMT_A16B16G16R16F && paperWhite ? paperWhite() : 0;
    shot={q.Width,q.Height,q.Format,white,{},std::move(copy)};
    GetLocalTime(&shot.time);
    HANDLE t=CreateThread(nullptr,0,WritePhoto,nullptr,0,nullptr);
    if (!t) { shot.pixels.reset(); return false; }
    CloseHandle(t);
    return true;
}

// A narrow Options strip in the back buffer's own format. Upload only when
// the caption changes. The copy comes after readback, before Present.
struct Help {
    IDirect3DSurface9* surface{};
    unsigned shown{};
    Status message{};
    RECT dest{};
    void Clear() {
        if (surface) surface->Release();
        surface=nullptr;
    }
    bool Make(IDirect3DDevice9* d, D3DSURFACE_DESC q, unsigned value, Status state) {
        Clear();
        int bytes=panel::PixelSize(q.Format);
        if (!bytes) return false;
        int w=int(q.Width), h=std::clamp(int(q.Height/30),24,80);
        if (w<640 || q.Height<240) return false;
        char text[256];
        const char* action=state==Failed ? "Save failed - check folder and disk" :
                           state==Writing || state==Requested ? "Saving..." : state==Saved ? "Saved" :
                           state==PngOnly ? "PNG saved - HDR file failed" : "Enter save";
        sprintf_s(text,"WASD fly   Jump/crouch rise/drop   RShift fast   Alt slow   Q/E roll   Wheel %u   |   %s   Esc back",
                  value,action);
        panel::game::Font font;
        for (int size=h*3/4; size>0; --size) {
            if (!font.Make(size,panel::game::Typeface(),panel::game::Bold,text)) return false;
            if (font.Width(text)<=w-20) break;
        }
        ComPtr<IDirect3DSurface9> system;
        D3DLOCKED_RECT lock{};
        if (SUCCEEDED(d->CreateOffscreenPlainSurface(w,h,q.Format,D3DPOOL_SYSTEMMEM,&system,nullptr)) &&
            SUCCEEDED(system->LockRect(&lock,nullptr,0))) {
            panel::game::OpaquePanel bar{lock,w,h,q.Format};
            bar.Clear();
            bar.Text(font,(w-font.Width(text))/2,(h-font.height)/2,text,state==Failed ? panel::game::Red : panel::game::Blue);
            if (FAILED(system->UnlockRect())) return false;
            if (SUCCEEDED(d->CreateRenderTarget(w,h,q.Format,D3DMULTISAMPLE_NONE,0,FALSE,&surface,nullptr)) &&
                FAILED(d->UpdateSurface(system.Get(),nullptr,surface,nullptr))) Clear();
        }
        dest={0,LONG(q.Height)-h,w,LONG(q.Height)};
        shown=value; message=state;
        return surface!=nullptr;
    }
} help;
using ResetFn=HRESULT(WINAPI*)(IDirect3DDevice9*,D3DPRESENT_PARAMETERS*);
ub::DeviceMethod<ResetFn,16> resetMethod;
HRESULT WINAPI Reset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* pp) {
    reset.store(true);
    help.Clear();
    return resetMethod.Previous(d)(d,pp);
}
decltype(ub::Shared().wantsCounter) wants;
decltype(ub::Shared().drawCounter) counter;
bool Wants() {
    return strip.load(std::memory_order_relaxed) || (!ub::inPhoto && wants && wants());
}
void Draw(IDirect3DDevice9* d, IDirect3DSurface9* bb) {
    unsigned value=strip.load();
    if (value==~0u) {
        help.Clear();
        if (ub::resumeCounter) ub::resumeCounter();
        strip.compare_exchange_strong(value,0);
        value=0;
    }
    if (!value) {
        if (!ub::inPhoto && counter) counter(d,bb);
        return;
    }
    D3DSURFACE_DESC q;
    if (FAILED(bb->GetDesc(&q)) || FAILED(d->TestCooperativeLevel()) ||
        (!help.surface && !resetMethod.Install(d,Reset,"Photo device reset"))) {
        reset.store(true); return;
    }
    Status before=Requested;
    if (status.compare_exchange_strong(before,Writing) && !Capture(d,bb,q)) {
        ub::Log("Photo: could not read picture");
        status.store(Failed);
    }
    Status state=status.load();
    if ((!help.surface || value!=help.shown || state!=help.message) && !help.Make(d,q,value,state)) {
        ub::Log("Photo: help unavailable"); reset.store(true); return;
    }
    if (FAILED(d->StretchRect(help.surface,nullptr,bb,&help.dest,D3DTEXF_NONE))) reset.store(true);
}

struct Vec { float x,y,z; };
struct View { Vec pos; int pitch,yaw,roll; float fov; };
struct Controls {
    float forward, right, up, turn, look, roll, mx, my;
    bool fast, slow;
};
struct Camera {
    Vec origin;
    double x,y,z, pitch,yaw,roll;
    float fov;
    static constexpr double angle=3.141592653589793/32768;
    void Start(Vec anchor, View v) {
        origin=anchor;
        x=v.pos.x; y=v.pos.y; z=v.pos.z;
        pitch=short(v.pitch); yaw=short(v.yaw); roll=short(v.roll);
        fov=std::clamp(v.fov,10.f,120.f);
    }
    void Move(Controls c, double dt) {
        dt=std::clamp(dt,0.,.1);
        double fine=c.slow ? .15 : 1;
        double scale=fine*fov/90;
        pitch=std::clamp(pitch+scale*(c.look*dt*19000+c.my*14),-16380.,16380.);
        yaw=std::remainder(yaw+scale*(c.turn*dt*24000+c.mx*14),65536.);
        roll=std::remainder(roll+fine*c.roll*dt*12000,65536.);
        double sp=sin(pitch*angle), cp=cos(pitch*angle), sy=sin(yaw*angle), cy=cos(yaw*angle);
        double dx=c.forward*cp*cy-c.right*sy, dy=c.forward*cp*sy+c.right*cy, dz=c.forward*sp+c.up;
        double step=dt*fine*(c.fast ? 1800 : 400)/std::max(1.,sqrt(dx*dx+dy*dy+dz*dz));
        x+=dx*step; y+=dy*step; z+=dz*step;
        dx=x-origin.x; dy=y-origin.y; dz=z-origin.z;
        double r=sqrt(dx*dx+dy*dy+dz*dz);
        constexpr double limit=50*100-1; // one centimetre for rounding to the engine's floats
        if (r>limit) {
            x=origin.x+dx*limit/r; y=origin.y+dy*limit/r; z=origin.z+dz*limit/r;
        }
    }
    View Get() const { return {{float(x),float(y),float(z)},int(pitch),int(yaw),int(roll),fov}; }
} camera;
template<class T> struct Array {
    T* data; int size,capacity;
    bool Valid(int max) const { return size>=0 && size<=max && size<=capacity && (!size || data); }
};
struct Bind { FName key; Array<wchar_t> command; unsigned modifiers; };
bool Is(void* object, void* cls) { return object && ub::ClassOf(object)==cls; }
struct Classes {
    void *story, *pc, *pawn, *input, *cam, *hud, *hudScene;
    bool Resolve() {
        auto cls=[](const char* name) { return ub::FindObject("Class",name); };
        story=cls("TdGame.TdSPStoryGame");
        pc=cls("TdGame.TdPlayerController"); pawn=cls("TdGame.TdPlayerPawn");
        input=cls("TdGame.TdPlayerInput"); cam=cls("TdGame.TdPlayerCamera");
        hud=cls("TdGame.TdSPHUD"); hudScene=cls("TdGame.TdUIScene_HUD");
        auto world=cls("Engine.WorldInfo"), view=cls("Engine.GameViewportClient"), level=cls("Engine.LevelStreaming");
        using ub::FieldOffset;
        return story && pc && pawn && input && cam && hud && hudScene &&
            FieldOffset(cls("Engine.Engine"),"GamePlayers")==0x2BC && FieldOffset(cls("Engine.Engine"),"GameViewport")==0x2C8 &&
            FieldOffset(cls("Engine.GameEngine"),"TravelURL")==0x444 && FieldOffset(cls("Engine.Player"),"Actor")==0x40 &&
            FieldOffset(view,"UIController")==0x5C && FieldOffset(view,"ViewportConsole")==0x60 &&
            FieldOffset(cls("TdGame.TdUIInteraction"),"BlockUIInputSemaphore")==0x1A8 &&
            FieldOffset(cls("TdGame.TdUIInteraction"),"SceneClient")==0x78 &&
            FieldOffset(cls("TdGame.TdGameUISceneClient"),"ActiveScenes")==0xF8 &&
            FieldOffset(hudScene,"SceneInputMode")==0x1EC && FieldOffset(hud,"PendingPauseTicks")==0x4CC &&
            FieldOffset(pc,"Pawn")==0x1C0 && FieldOffset(pc,"PlayerCamera")==0x2D0 &&
            FieldOffset(pc,"WorldInfo")==0x9C && FieldOffset(pc,"myHUD")==0x338 &&
            FieldOffset(pc,"PlayerInput")==0x420 && FieldOffset(pc,"bCinematicMode")==0x2EC &&
            FieldOffset(pc,"bIgnoreMoveInput")==0x2FD && FieldOffset(pc,"bIgnoreLookInput")==0x2FE &&
            FieldOffset(pc,"bIgnoreButtonInput")==0x575 && FieldOffset(pc,"CurrentForcedLookAtPoint")==0x570 &&
            FieldOffset(pc,"LODDistanceFactor")==0x318 && FieldOffset(pc,"OnlineSub")==0x478 &&
            FieldOffset(pawn,"Controller")==0x1CC && FieldOffset(pawn,"Health")==0x2B8 &&
            FieldOffset(pawn,"bDeleteMe")==0x3C && FieldOffset(pawn,"bPlayedDeath")==0x1E4 &&
            FieldOffset(pawn,"Location")==0xE8 && FieldOffset(pawn,"MovementState")==0x4FE &&
            FieldOffset(input,"PressedKeys")==0x84 && FieldOffset(input,"Bindings")==0x6C &&
            FieldOffset(cam,"CameraCache")==0x4D0 && FieldOffset(cam,"bLockedFOV")==0x1D0 &&
            FieldOffset(cam,"LockedFOV")==0x1D4 && FieldOffset(cam,"ViewTarget")==0x4F0 &&
            FieldOffset(cam,"PendingViewTarget")==0x51C && FieldOffset(world,"Game")==0xCC4 &&
            FieldOffset(world,"Pauser")==0xC54 && FieldOffset(world,"NextURL")==0xCFC &&
            FieldOffset(world,"StreamingLevels")==0xBEC && FieldOffset(world,"bBegunPlay")==0x1D0 &&
            FieldOffset(level,"LoadedLevel")==0x44 && FieldOffset(level,"bIsVisible")==0x60 &&
            ub::races::boards.Resolve();
    }
} types;

bool Menu(void* viewport) {
    auto console=At<void*>(viewport,0x60);
    auto state=console ? At<void*>(console,0x18) : nullptr;
    if (state && At<void*>(state,0x1C)!=ub::ClassOf(console)) return true;
    auto ui=At<void*>(viewport,0x5C);
    auto client=ui ? At<void*>(ui,0x78) : nullptr;
    if (!client || At<int>(ui,0x1A8)) return true;
    auto scenes=At<Array<void*>>(client,0xF8);
    if (!scenes.Valid(64)) return true;
    for (int i=0; i<scenes.size; ++i)
        if (auto s=scenes.data[i]; s && !ub::IsA(s,types.hudScene) && At<BYTE>(s,0x1EC)) return true;
    return false;
}
bool Loaded(Array<void*> levels) {
    if (!levels.Valid(1024)) return false;
    bool visible=false;
    for (int i=0; i<levels.size; ++i) if (auto l=levels.data[i]) {
        unsigned f=At<unsigned>(l,0x60);
        if ((f&0x406) || ((f&0x181) && !At<void*>(l,0x44)) || ((f&0x100) && !(f&1))) return false;
        visible|=(f&1)!=0;
    }
    return visible;
}
struct Player {
    void *world, *info, *pc, *pawn, *input, *cam, *view;
    bool operator==(const Player&) const = default;
    bool Read() {
        auto e=Global<void*>(0x1FF8B20);
        world=Global<void*>(0x1FFBCA4);
        if (!e || !world || At<int>(e,0x2C0)!=1 || At<int>(e,0x448)>1) return false;
        auto users=At<void**>(e,0x2BC);
        pc=users && *users ? At<void*>(*users,0x40) : nullptr;
        if (!Is(pc,types.pc)) return false;
        info=At<void*>(pc,0x9C); view=At<void*>(e,0x2C8);
        pawn=At<void*>(pc,0x1C0); input=At<void*>(pc,0x420); cam=At<void*>(pc,0x2D0);
        auto game=info ? At<void*>(info,0xCC4) : nullptr;
        auto hud=At<void*>(pc,0x338);
        // Speedruns derive from story. Require the exact class.
        if (!Is(game,types.story) || !Is(pawn,types.pawn) || !Is(cam,types.cam) ||
            !view || !At<void*>(view,0x44) || !ub::IsA(input,types.input) || !ub::IsA(hud,types.hud) ||
            At<void*>(pawn,0x9C)!=info || At<void*>(pawn,0x1CC)!=pc ||
            At<int>(pawn,0x2B8)<=0 || (At<unsigned>(pawn,0x3C)&0x40) || (At<unsigned>(pawn,0x1E4)&0x80000) ||
            At<BYTE>(pawn,0x4FE)==93 || At<int>(hud,0x4CC) || At<void*>(info,0xC54) ||
            At<int>(info,0xD00)>1 || (At<unsigned>(info,0x1D0)&0x2700)!=0x200 ||
            (At<unsigned>(pc,0x2EC)&0x9C280) || At<void*>(pc,0x570) ||
            At<BYTE>(pc,0x2FD) || At<BYTE>(pc,0x2FE) || At<BYTE>(pc,0x575) ||
            At<void*>(cam,0x4F0)!=pawn || At<void*>(cam,0x51C) || !GetActiveWindow() ||
            GetActiveWindow()!=GetForegroundWindow()) return false;
        return !Menu(view) && Loaded(At<Array<void*>>(info,0xBEC)) &&
            At<void*>(pc,0x478)==At<void*>(game,0x308) && ub::races::boards.Offline(game);
    }
} player;

const wchar_t* Name(FName key) {
    if (!key.number && key.index>0 && key.index<Global<int>(0x204E7DC))
        if (auto p=Global<char**>(0x204E7D8)[key.index]) return (wchar_t*)(p+0x10);
    return L"";
}
struct Button { FName key; bool before, down; int pad; };
struct Input {
    Button held[128];
    int count;
    float mx,my,lx,ly,rx,ry;
    bool leave;
    Button* Find(FName key) {
        for (int i=0; i<count; ++i) if (held[i].key.index==key.index && held[i].key.number==key.number) return held+i;
        return nullptr;
    }
    void Change(FName k, bool down, int pad) {
        auto b=Find(k);
        if (!b && down && count<int(_countof(held))) { b=&held[count++]; *b={k,false,false,pad}; }
        if (b) { b->down=down; b->pad=pad; }
    }
    bool Start(void* device) {
        *this={};
        auto keys=At<Array<FName>>(device,0x84);
        if (!keys.Valid(_countof(held))) return false;
        for (int i=0; i<keys.size; ++i) held[count++]={keys.data[i],true,true,0};
        return true;
    }
    // Only release buttons the game already knew about. A photo-only
    // press must never become a jump, shot or pause on return.
    void Release(void* view) {
        auto send=(InputKey_t)0xB38A30;
        for (int i=0; i<count; ++i) if (held[i].before && !held[i].down)
            send((char*)view+0x3C,nullptr,At<void*>(view,0x44),0,held[i].key,1,1,held[i].pad);
    }
    void Move(double dt) {
        Controls c{};
        auto binds=At<Array<Bind>>(player.input,0x6C);
        if (!binds.Valid(4096)) { leave=true; return; }
        for (int i=0; i<count; ++i) if (held[i].down) {
            auto key=held[i].key;
            auto name=Name(key);
            auto is=[&](const wchar_t* s) { return !_wcsicmp(name,s); };
            c.forward+=float(is(L"W")-is(L"S")); c.right+=float(is(L"D")-is(L"A"));
            c.roll+=float(is(L"E")-is(L"Q"));
            bool shift=is(L"LeftShift") || is(L"RightShift");
            c.fast|=is(L"XboxTypeS_RightTrigger") || is(L"LeftControl") || is(L"RightControl");
            c.slow|=is(L"LeftAlt") || is(L"RightAlt") || is(L"XboxTypeS_RightShoulder");
            for (int j=binds.size; j--;) {
                auto& b=binds.data[j];
                if (b.key.index!=key.index || b.key.number || (b.modifiers&7)) continue;
                auto cmd=b.command;
                if (cmd.Valid(1024) && cmd.size>1 && !cmd.data[cmd.size-1]) {
                    // Space also skips movies. Left Shift is crouch on a stock profile.
                    size_t n=wcscspn(cmd.data,L" |\t");
                    if (n==8 && !_wcsnicmp(cmd.data,L"GBA_Jump",n)) { c.up+=1; shift=false; }
                    if (n==10 && !_wcsnicmp(cmd.data,L"GBA_Crouch",n)) { c.up-=1; shift=false; }
                }
                break;
            }
            c.fast|=shift;
        }
        c.mx=mx; c.my=my; mx=my=0;
        c.forward+=ly; c.right+=lx; c.turn=rx; c.look=ry;
        camera.Move(c,dt);
    }
} input;
float Stick(float value) {
    if (!std::isfinite(value)) return 0;
    return std::copysign(std::clamp((std::abs(value)-.2f)/.8f,0.f,1.f),value);
}
int __fastcall Axis(void*,void*,void*,int,FName key,float amount,float,int) {
    auto name=Name(key);
    if (!_wcsicmp(name,L"MouseX")) input.mx+=amount;
    else if (!_wcsicmp(name,L"MouseY")) input.my+=amount;
    else if (!_wcsicmp(name,L"XboxTypeS_LeftX")) input.lx=Stick(amount);
    else if (!_wcsicmp(name,L"XboxTypeS_LeftY")) input.ly=Stick(amount);
    else if (!_wcsicmp(name,L"XboxTypeS_RightX")) input.rx=Stick(amount);
    else if (!_wcsicmp(name,L"XboxTypeS_RightY")) input.ry=Stick(amount);
    return 1;
}

int hot;
void Ready();
void Post(float);
bool Early() {
    if (!ub::steps::Find("Renderer")) return false;
    wants=ub::Shared().wantsCounter; counter=ub::Shared().drawCounter;
    ub::Shared().wantsCounter=Wants;
    ub::Shared().drawCounter=Draw;
    return true;
}
UB_MODULE(photo,"Photo",Early,Ready,nullptr,nullptr);

int __fastcall Key(void* self,void* edx,void* vp,int id,FName k,int ev,float amount,int pad) {
    if (!ub::inPhoto) {
        if (ev==0 && k.index==hot && !k.number) {
            Player p{};
            if (p.Read()) {
                auto binds=At<Array<Bind>>(p.input,0x6C);
                bool free=binds.Valid(4096);
                for (int i=0; free && i<binds.size; ++i)
                    if (binds.data[i].key.index==hot && binds.data[i].command.size>1) free=false;
                if (free) { player=p; photo_module.postTick=Post; return 1; }
            }
        }
        return ((InputKey_t)0xB38A30)(self,edx,vp,id,k,ev,amount,pad);
    }
    if (ev==0 || ev==1) input.Change(k,ev==0,pad);
    if (ev!=0) return 1;
    auto name=Name(k);
    if (k.index==hot || !_wcsicmp(name,L"Escape")) input.leave=true;
    else if (!_wcsicmp(name,L"MouseScrollUp")) camera.fov=std::max(10.f,camera.fov-2);
    else if (!_wcsicmp(name,L"MouseScrollDown")) camera.fov=std::min(120.f,camera.fov+2);
    else if (!_wcsicmp(name,L"Enter") && strip.load()) {
        auto s=status.load();
        if (s!=Writing && s!=Requested) status.store(Requested);
    }
    return 1;
}

// All these sites run on the game thread. Only the assigned key listens
// between sessions. World is also used by Original 62, exclusively.
void __fastcall World(void* world,void*,int type,float dt) {
    if (ub::inPhoto && world==player.world && type==2) {
        input.Move(dt);
        return;
    }
    input.leave=true;
    ((void(__thiscall*)(void*,int,float))0xB5B830)(world,type,dt);
}
int __fastcall Paused(void*,void*) { return 1; }
void __fastcall Streaming(void*,void*,void*) {}
void* __fastcall Viewpoint(void* user,void*,void* family,void* eye,void* rot,void* viewport) {
    using Calc=void*(__thiscall*)(void*,void*,void*,void*,void*);
    const auto calc=(Calc)0xB400E0;
    if (At<void*>(user,0x40)!=player.pc || At<void*>(player.pc,0x2D0)!=player.cam) {
        input.leave=true;
        return calc(user,family,eye,rot,viewport);
    }
    auto& cache=At<View>(player.cam,0x4D4);
    auto& flags=At<unsigned>(player.cam,0x1D0);
    auto& locked=At<float>(player.cam,0x1D4);
    auto& lod=At<float>(player.pc,0x318);
    View was=cache;
    unsigned oldFlags=flags;
    float oldLocked=locked, oldLod=lod, oldFov=ub::Shared().shownFov;
    cache=camera.Get(); flags|=1; locked=cache.fov;
    void* result=calc(user,family,eye,rot,viewport);
    cache=was; flags=oldFlags; locked=oldLocked; lod=oldLod; ub::Shared().shownFov=oldFov;
    if (result) strip.store(unsigned(camera.fov+.5f));
    return result;
}
struct Site {
    uintptr_t at, original;
    void* replacement;
    bool slot=false;
    struct Bytes { BYTE value[6]; };
    size_t Size() const { return slot ? 4 : replacement ? 5 : 6; }
    Bytes Code(bool use) const {
        // Skip the complete canvas HUD, subtitle and viewport PostRender block.
        if (!replacement) return use ? Bytes{0x90,0xE9,0x8C,4,0,0} : Bytes{0x0F,0x84,0x8C,4,0,0};
        uintptr_t to=use ? uintptr_t(replacement) : original;
        Bytes bytes{0xE8};
        if (!slot) to-=at+5;
        memcpy(bytes.value+!slot,&to,4);
        return bytes;
    }
    bool Check(bool use) const { return ub::Same(at,Code(use).value,Size(),"Photo"); }
    bool Set(bool use) const { return ub::PatchBytes(at,Code(use).value,Code(!use).value,Size(),"Photo"); }
};
const Site keySite{0x1D178B0,0xB38A30,(void*)Key,true};
const Site sites[]={
    {0xECD737,0xB5B830,(void*)World},
    {0x1D178B8,0xB38BF0,(void*)Axis,true},
    {0xB42798,0xB400E0,(void*)Viewpoint},
    {0xB43066,0xB8BB10,(void*)Streaming},
    {0xECE068,0xB8BB10,(void*)Streaming},
    {0xECE0A6,0xB53A30,(void*)Paused},
    {0xB43408,0,nullptr}
};
bool Install() {
    if (!keySite.Check(true)) return false;
    for (auto& s:sites) if (!s.Check(false)) return false;
    for (size_t i=0; i<_countof(sites); ++i) if (!sites[i].Set(true)) {
        while (i) sites[--i].Set(false);
        return false;
    }
    return true;
}
// Movement history expires if its owner misses even one simulation tick.
// Keep these counters and the debris clock at the last completed step.
struct Step {
    const char* name;
    ub::Module* m{};
    void (*pre)(float){};
    void (*post)(float){};
    void Hold() {
        m=ub::steps::Find(name);
        if (!m) return;
        pre=m->preTick; post=m->postTick;
        m->preTick=m->postTick=nullptr;
    }
    void Resume() {
        if (!m || !m->on) return;
        m->preTick=pre; m->postTick=post;
    }
} steps[]={{"PawnPhysics"},{"PawnMoves"},{"Turning"},{"EngineRates"},{"StockWindows"},
           {"Glide"},{"Debris"},{"EffectsPhysics"},{"Play"},
           {"Practice"},{"FrameRateCounter"},{"QuickKeys"}};
void Post(float) {
    Player p{};
    bool ok=hot && p.Read() && p==player;
    if (ub::inPhoto) {
        if (ok && !reset.load() && !input.leave) return;
        strip.store(~0u); // release the strip on the render thread
        Status pending=Requested;
        status.compare_exchange_strong(pending,Idle);
        ub::inPhoto=false;
        for (auto& s:sites) s.Set(false);
        for (auto& step:steps) step.Resume();
        if (p.input==player.input && p.view==player.view && At<void*>(p.view,0x44)) input.Release(p.view);
        ub::Log("Photo: resumed");
    } else if (ok && input.Start(p.input) && Install()) {
        View initial=At<View>(p.cam,0x4D4);
        if (At<unsigned>(p.cam,0x1D0)&1) initial.fov=At<float>(p.cam,0x1D4);
        else if (ub::Shared().shownFov>0) initial.fov=ub::Shared().shownFov;
        panel::game::Enable();
        camera.Start(At<Vec>(p.pawn,0xE8),initial);
        for (auto& step:steps) step.Hold();
        if (status.load()!=Writing) status.store(Idle);
        reset.store(false);
        if (ub::suspendQuickKeys) ub::suspendQuickKeys(p.view);
        ub::inPhoto=true;
        ub::Log("Photo: frozen, FOV %.1f",camera.fov);
        return;
    }
    photo_module.postTick=nullptr;
    player={};
}
bool Reserved(const char* value) {
    ub::Shortcuts shortcuts;
    shortcuts.Read();
    if (shortcuts.ReservedForPhoto(value)) return true;
    for (auto key:{"Escape","Enter","W","A","S","D","Q","E","LeftControl","RightControl","LeftAlt","RightAlt",
                   "LeftShift","RightShift","MouseScrollUp","MouseScrollDown","MouseX","MouseY"})
        if (!_stricmp(value,key)) return true;
    return false;
}
void Apply(const char* value) {
    static bool resolved;
    int next=0;
    if (*value && strcmp(value,"0")) {
        wchar_t name[64];
        if (!Reserved(value) && strlen(value)<_countof(name) &&
            MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value,-1,name,_countof(name))) {
            for (int i=1; i<Global<int>(0x204E7DC); ++i)
                if (!_wcsicmp(Name({i,0}),name)) { next=i; break; }
        }
        if (next && !resolved) {
            resolved=types.Resolve();
            if (!resolved) { ub::Log("SKIP Photo: player or online layout"); next=0; }
        } else if (!next) ub::Log("SKIP Photo: unknown or reserved key %s",value);
    }
    if (!!next!=!!hot && !keySite.Set(next!=0)) return;
    hot=next;
    if (hot) ub::Log("Photo: armed %s",value);
}
void Ready() {
    paperWhite=(float(*)())ub::Want("PhotoWhite");
    ub::CfgStr("Photo","Folder","",folder,sizeof folder);
    char value[64];
    ub::CfgStr("Photo","Key","F11",value,sizeof value);
    Apply(value);
    ub::RegisterMenuSetting("Photo","Key",Apply);
}
} // namespace
