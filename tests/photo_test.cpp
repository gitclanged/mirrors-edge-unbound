// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW user32.lib
#include "game_image.h"
#include "../src/ui/photo.cpp"
#include <filesystem>
#include <fstream>

ub::Module* ub::steps::Find(const char*) { return nullptr; }
void* ub::FindObject(const char*, const char*) { return nullptr; }
int ub::FieldOffset(void*, const char*) { return -1; }
bool ub::IsA(const void*, const void*) { return false; }
bool ub::Same(uintptr_t at,const void* bytes,size_t n,const char*) {
    return !memcmp((void*)at,bytes,n);
}
void ub::CfgStr(const char* section, const char* key, const char* fallback, char* out, size_t n) {
    if (!strcmp(section,"Practice") && !strcmp(key,"SaveKey")) fallback = "K";
    if (!strcmp(section,"Keys") && !strcmp(key,"HideHUD")) fallback = "F3";
    strcpy_s(out,n,fallback);
}
uintptr_t fail;
bool ub::PatchBytes(uintptr_t at,const void* to,const void* from,size_t n,const char*) {
    if (at==fail || !Same(at,from,n,"")) return false;
    memcpy((void*)at,to,n);
    return true;
}

namespace {
void Sites() {
    game::Load(false);
    CHECK(keySite.Check(false) && keySite.Set(true));
    for (auto& site:sites) CHECK(site.Check(false));
    for (auto& site:sites) {
        fail=site.at;
        CHECK(!Install());
        for (auto& s:sites) CHECK(s.Check(false));
        fail=0;
        Global<BYTE>(site.at)^=1;
        CHECK(!Install());
        Global<BYTE>(site.at)^=1;
        for (auto& s:sites) CHECK(s.Check(false));
    }
    CHECK(Install());
    for (auto& site:sites) CHECK(site.Check(true) && site.Set(false) && site.Check(false));
    CHECK(keySite.Set(false));
}
void Buttons() {
    // The engine image is mapped by Sites. Supply just the names used by this profile.
    struct Entry { char pad[16]; wchar_t text[32]; } names[]={
        {{},L""},{{},L"LeftShift"},{{},L"SpaceBar"},{{},L"RightShift"},{{},L"MouseScrollUp"},
        {{},L"MouseScrollDown"},{{},L"Escape"},{{},L"MouseX"},{{},L"XboxTypeS_LeftY"},{{},L"Enter"}};
    char* table[_countof(names)];
    for (int i=0; i<int(_countof(names)); ++i) table[i]=(char*)&names[i];
    Global<char**>(0x204E7D8)=table;
    Global<int>(0x204E7DC)=_countof(table);
    wchar_t down[]=L"GBA_Crouch", up[]=L"GBA_Jump | SkipMovie";
    Bind binds[]={{{1,0},{down,_countof(down),_countof(down)},0},{{2,0},{up,_countof(up),_countof(up)},0}};
    BYTE device[256]{};
    At<Array<Bind>>(device,0x6C)={binds,2,2};
    player.input=device;
    CHECK(input.Start(device));
    ub::inPhoto=true;
    camera.Start({},{ {},0,0,0,90});
    auto button=[](int k,int event=0) { CHECK(Key(nullptr,nullptr,nullptr,0,{k,0},event,1,0)); };
    button(1); input.Move(.1); button(1,1);
    CHECK(camera.z==-40);
    button(2); button(3); input.Move(.1); button(2,1); button(3,1);
    CHECK(camera.z==140);
    Axis(nullptr,nullptr,nullptr,0,{7,0},2,0,0);
    Axis(nullptr,nullptr,nullptr,0,{8,0},1,0,1);
    input.Move(.01); input.Move(.01);
    CHECK(camera.yaw==28 && camera.x>7.9);
    for (int i=0;i<80;++i) button(4);
    CHECK(camera.fov==10);
    for (int i=0;i<80;++i) button(5);
    CHECK(camera.fov==120);
    strip.store(120);
    status.store(Writing); button(9); CHECK(status.load()==Writing);
    status.store(Idle); button(9); CHECK(status.load()==Requested);
    button(6); CHECK(input.leave);
    ub::inPhoto=false;
    strip.store(0);
    status.store(Idle);
    player={};
    Global<char**>(0x204E7D8)=nullptr;
    Global<int>(0x204E7DC)=0;
}
void Motion() {
    for (int rate:{30,62,144,1000,3072}) {
        Camera c{};
        c.Start({100,10,0},{{100,10,0},0,0,0,90});
        Controls k{}; k.forward=1;
        for (int i=0;i<rate;++i) c.Move(k,1./rate);
        CHECK(std::abs(c.x-100-400)<.001);
        k.slow=true;
        for (int i=0;i<rate;++i) c.Move(k,1./rate);
        CHECK(std::abs(c.x-560)<.001);
        k={}; k.turn=1; k.look=-1; k.roll=1;
        for (int i=0;i<rate;++i) c.Move(k,1./rate);
        CHECK(std::abs(c.yaw-24000)<.01 && c.pitch==-16380 && std::abs(c.roll-12000)<.01);
        k={}; k.fast=true; k.right=1; k.up=1;
        for (int i=0;i<4*rate;++i) c.Move(k,1./rate);
        auto v=c.Get();
        CHECK(std::hypot(v.pos.x-100,v.pos.y-10,v.pos.z)<=50*100);
    }
    CHECK(Stick(.18f)==0 && Stick(-1.f)==-1 && Stick(1)==1);
    CHECK(Reserved("f5") && Reserved("Escape") && !Reserved("F11"));
    CHECK(Reserved("k") && Reserved("F3"));
    wants = [] { return true; };
    ub::inPhoto = true;
    CHECK(!Wants());
    counter = [](IDirect3DDevice9*, IDirect3DSurface9*) { CHECK(false); };
    Draw(nullptr,nullptr);
    ub::inPhoto = false;
    CHECK(Wants());
    counter = nullptr;
    static int restarts;
    ub::resumeCounter = [] { ++restarts; };
    strip.store(~0u);
    Draw(nullptr,nullptr);
    Draw(nullptr,nullptr);
    CHECK(restarts == 1 && !strip.load());
    ub::resumeCounter = nullptr;
    BYTE l[128]{};
    void* list[]={l};
    At<unsigned>(l,0x60)=0x181;
    CHECK(!Loaded({list,1,1}));
    At<void*>(l,0x44)=l;
    CHECK(Loaded({list,1,1}));
    for (unsigned f:{0x180u,0x183u,0x185u,0x581u}) {
        At<unsigned>(l,0x60)=f;
        CHECK(!Loaded({list,1,1}));
    }
    CHECK(!Loaded({list,2,1}));
    input={};
    input.Change({8,0},true,0); input.Change({8,0},false,0);
    CHECK(input.count==1 && !input.held[0].before && !input.held[0].down);
}
void Pixels() {
    CHECK(Linear(0x3C00)==1 && Linear(0x4000)>4 && Linear(0xFFFF)==0 && Linear(0xBC00)==0);
    CHECK(Shoulder(.6f)==1);
    float last=0;
    for (float x=.01f;x<10;x+=.01f) {
        float y=x*Shoulder(x);
        CHECK(y>last && y<1);
        last=y;
    }
    for (auto f:{D3DFMT_X8R8G8B8,D3DFMT_A8R8G8B8,D3DFMT_A2B10G10R10,D3DFMT_A2R10G10B10,D3DFMT_A16B16G16R16F}) {
        auto p=panel::Pack(f,0x317EFF);
        Shot s{1,1,f,0,{},std::make_unique<BYTE[]>(8)};
        memcpy(s.pixels.get(),&p,8);
        BYTE row[3];
        Convert(s,0,row,false);
        CHECK(row[0]==255 && row[1]==126 && row[2]==49);
    }
}
void Files() {
    namespace fs=std::filesystem;
    CHECK(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)));
    auto path=fs::absolute("build")/(L"photo-\u00e9-"+std::to_wstring(GetCurrentProcessId()));
    CHECK(!fs::exists(path));
    strcpy_s(folder,ub::paths::Utf8(path.c_str()).text);
    constexpr int width=64;
    Shot s{width,32,D3DFMT_A16B16G16R16F,240,{},std::make_unique<BYTE[]>(width*32*8)};
    GetLocalTime(&s.time);
    auto p=(WORD*)s.pixels.get();
    for (int i=0;i<width*32;++i,p+=4) p[0]=p[1]=p[2]=p[3]=(i%width<32 ? 0x3C00 : 0x3E00);
    CHECK(Save(s)==Saved);
    CHECK(Save(s)==Saved);
    int png=0,xr=0;
    ComPtr<IWICImagingFactory> factory;
    CHECK(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))));
    for (auto& f:fs::directory_iterator(path)) {
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        CHECK(SUCCEEDED(factory->CreateDecoderFromFilename(f.path().c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder)));
        CHECK(SUCCEEDED(decoder->GetFrame(0,&frame)));
        UINT w,h;
        CHECK(SUCCEEDED(frame->GetSize(&w,&h)) && w==s.w && h==s.h);
        WICRect first{0,0,width,1};
        if (f.path().extension()==L".png") {
            ++png;
            BYTE row[width*3];
            CHECK(SUCCEEDED(frame->CopyPixels(&first,sizeof row,sizeof row,row)));
            CHECK(row[0]>200 && row[0]<row[3*40] && row[3*40]<255);
        } else {
            ++xr;
            ComPtr<IWICFormatConverter> out;
            CHECK(SUCCEEDED(factory->CreateFormatConverter(&out)));
            CHECK(SUCCEEDED(out->Initialize(frame.Get(),GUID_WICPixelFormat128bppRGBAFloat,
                                            WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)));
            float row[width*4];
            CHECK(SUCCEEDED(out->CopyPixels(&first,sizeof row,sizeof row,(BYTE*)row)));
            CHECK(std::abs(row[0]-3)<.1f && row[40*4]>6);
        }
    }
    CHECK(xr==2 && png==2);
    auto block=path/L"file";
    std::ofstream(block)<<"untouched";
    strcpy_s(folder,ub::paths::Utf8(block.c_str()).text);
    CHECK(Save(s)==Failed && fs::file_size(block)==9);
    fs::remove_all(path);
    factory.Reset();
    CoUninitialize();
}
}
int main() {
    Motion(); Pixels(); Files(); Sites(); Buttons();
    puts("Photo: controls, limits, WIC PNG + HDR round trip, collisions, file failure and all reversible sites passed");
}
