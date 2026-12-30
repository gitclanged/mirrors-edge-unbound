// Run from the directory containing the freshly built x86 d3d9.dll.
// Uses a hidden window, no game or game assets. The readbacks are test-only.
#define NOMINMAX
#include "../src/render/fsr3_api.h"
#include <DirectXPackedVector.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
using DirectX::PackedVector::XMConvertFloatToHalf;
using DirectX::PackedVector::XMConvertHalfToFloat;
using Half = uint16_t;
using Color = std::array<Half,4>;
using Motion = std::array<Half,2>;
#define CHECK(x) do { if (!(x)) { std::printf("failed line %d %s\n",__LINE__,#x); std::exit(1); } } while (0)
#define HR(x) do { HRESULT hr = (x); if (FAILED(hr)) {std::printf("HRESULT %08lx\n",hr); CHECK(false);} } while (0)

struct Texture {
    ComPtr<IDirect3DTexture9> tex;
    ComPtr<IDirect3DSurface9> gpu, cpu;
    unsigned width, height;
    Texture(IDirect3DDevice9* d, unsigned w, unsigned h, D3DFORMAT fmt) : width(w), height(h) {
        HR(d->CreateTexture(w,h,1,D3DUSAGE_RENDERTARGET,fmt,D3DPOOL_DEFAULT,&tex,nullptr));
        HR(tex->GetSurfaceLevel(0,&gpu));
        HR(d->CreateOffscreenPlainSurface(w,h,fmt,D3DPOOL_SYSTEMMEM,&cpu,nullptr));
    }
    template<class T> void copy(IDirect3DDevice9* d, T* rows, bool read=false) {
        if (read) HR(d->GetRenderTargetData(gpu.Get(),cpu.Get()));
        D3DLOCKED_RECT lock;
        HR(cpu->LockRect(&lock,nullptr,read ? D3DLOCK_READONLY : 0));
        for (unsigned y=0; y<height; ++y) {
            auto row = static_cast<char*>(lock.pBits) + y*lock.Pitch;
            if (read) memcpy(rows+y*width,row,width*sizeof(T));
            else memcpy(row,rows+y*width,width*sizeof(T));
        }
        HR(cpu->UnlockRect());
        if (!read) HR(d->UpdateSurface(cpu.Get(),nullptr,gpu.Get(),nullptr));
    }
};

float halton(unsigned n, unsigned base) {
    float v=-.5f, a=1;
    for (;n;n/=base) { a/=base; v+=a*(n%base); }
    return v;
}

struct Sample { float value; bool moving; };
Sample scene(unsigned test, int t, float x, float y) {
    float u=x-48-1.375f*t;
    float v=y-70-.625f*t;
    if (test==1 && std::abs(u-.16f*y)<2.25f) return {1.4f,true};
    if (test==2 && std::abs(u)<31 && std::abs(v)<30)
        return {std::fmod(u+v+65,9.f)<4.5f ? 1.25f : .42f,true};
    if (std::abs(y-.46f*x-20)<.6f || std::fmod(x+.25f*y,17.f)<1.15f) return {.065f,false};
    return {y < 136-.23f*x ? .75f : .18f,false};
}

void testMode(IDirect3DDevice9* d, IUbFsr* api, int mode) {
    UbFsrInfo info;
    HR(api->GetInfo(&info));
    const unsigned w=info.width, h=info.height, W=info.outputWidth, H=info.outputHeight;
    std::printf("mode %d %ux%u -> %ux%u phases %u fp16 %u KiB %u\n",mode,w,h,W,H,info.phases,info.fp16,info.memoryKiB);
    CHECK((mode==1 ? w==W : w<W) && info.phases>=8);
    Texture color(d,w,h,D3DFMT_A16B16G16R16F), z(d,w,h,D3DFMT_R32F), vel(d,w,h,D3DFMT_G16R16F);
    Texture out(d,W,H,D3DFMT_A16B16G16R16F), mask(d,w,h,D3DFMT_L8);
    std::vector<Color> input(w*h), output(W*H), original(w*h);
    std::vector<Motion> motion(w*h);
    std::vector<float> depth(w*h);
    std::vector<uint8_t> zero(w*h);
    mask.copy(d,zero.data());
    UbFsrFrame f;
    f.color=color.tex.Get(); f.depth=z.tex.Get(); f.motion=vel.tex.Get(); f.output=out.tex.Get();
    f.width=w; f.height=h; f.outputWidth=W; f.outputHeight=H; f.nearPlane=10; f.fovY=1.24f; f.elapsedMs=2.f;
    CHECK(FAILED(api->Resolve(nullptr)));
    auto bad=f; bad.version=2; CHECK(FAILED(api->Resolve(&bad)));
    bad=f; bad.output=bad.color; CHECK(FAILED(api->Resolve(&bad)));
    bad=f; bad.motion=nullptr; CHECK(FAILED(api->Resolve(&bad)));
    bad=f; bad.width++; CHECK(FAILED(api->Resolve(&bad)));
    for (unsigned test=0;test<3;test++) {
        double err=0, baseline=0, local=0;
        int count=0, region=0;
        if (test) f.composition=f.reactive=mask.tex.Get();
        for (int t=0;t<32;++t) {
            f.reset=t==0;
            f.jitterX=halton(t%info.phases+1,2); f.jitterY=halton(t%info.phases+1,3);
            for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
                unsigned i=y*w+x;
                Sample s=scene(test,t,(x+.5f-f.jitterX)*W/w,(y+.5f-f.jitterY)*H/h);
                Half c=XMConvertFloatToHalf(s.value);
                input[i]={c,c,c,XMConvertFloatToHalf(s.moving ? 60.f : 300.f+float((x+y)%64))};
                depth[i]=s.moving ? .84f : .97f;
                motion[i]={XMConvertFloatToHalf(s.moving ? -1.375f*w/W : 0.f),
                           XMConvertFloatToHalf(s.moving && test==2 ? -.625f*h/H : 0.f)};
            }
            color.copy(d,input.data()); vel.copy(d,motion.data()); z.copy(d,depth.data());
            HR(api->Resolve(&f));
            out.copy(d,output.data(),true);
            if (!t) {
                color.copy(d,original.data(),true);
                CHECK(input==original);
            }
            for (unsigned y=0;y<H;++y) for (unsigned x=0;x<W;++x) {
                unsigned i=y*W+x, j=((2*y+1)*h/(2*H))*w+(2*x+1)*w/(2*W);
                CHECK(output[i][3]==input[j][3]);
                float v=XMConvertHalfToFloat(output[i][0]);
                CHECK(std::isfinite(v) && v>=0 && v<5);
                if (t<24) continue;
                float ref=0;
                for (int s=0;s<16;++s)
                    ref+=scene(test,t,x+(s%4+.5f)/4,y+(s/4+.5f)/4).value/16;
                err+=std::abs(v-ref);
                baseline+=std::abs(XMConvertHalfToFloat(input[j][0])-ref);
                ++count;
                if (std::abs(x-48.f-1.375f*t)<42 && std::abs(y-70.f-.625f*t)<42) {
                    local+=std::abs(v-ref);
                    ++region;
                }
            }
        }
        std::printf("%s 16x MAE %.6f point %.6f ROI %.6f\n",test==0 ? "still" : test==1 ? "bar" : "box",
                    err/count,baseline/count,local/region);
        CHECK(err < baseline && local/region < .14);
    }
    HR(api->GetInfo(&info));
    CHECK(info.frames==96);
}

int main() {
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    HWND window=CreateWindowW(L"STATIC",L"FSR offline",WS_OVERLAPPEDWINDOW,0,0,480,320,nullptr,nullptr,nullptr,nullptr);
    CHECK(window);
    ComPtr<IDirect3D9> d3d;
    d3d.Attach(Direct3DCreate9(D3D_SDK_VERSION));
    CHECK(d3d);
    ComPtr<IDirect3DDevice9> d;
    ComPtr<IUbFsr> api;
    for (int mode=0;mode<=5;++mode) {
        char value[]={char('0'+mode),0};
        SetEnvironmentVariableA("DXVK_UNBOUND_FSR31",mode==5 ? "s7310" : value);
        D3DPRESENT_PARAMETERS pp{};
        pp.Windowed=TRUE; pp.SwapEffect=D3DSWAPEFFECT_DISCARD; pp.hDeviceWindow=window;
        pp.BackBufferWidth=mode==4 ? 400 : 384; pp.BackBufferHeight=216;
        pp.BackBufferFormat=D3DFMT_X8R8G8B8; pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
        if (!d) {
            HR(d3d->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING,&pp,&d));
            CHECK(FAILED(d.As(&api)));
            ComPtr<IUbFsrSupport> support;
            HR(d.As(&support));
        } else {
            HR(d->Reset(&pp));
            if (!api) HR(d.As(&api));
            if (mode==5) {
                UbFsrInfo custom;
                HR(api->GetInfo(&custom));
                CHECK(custom.width==281 && custom.height==158);
            }
            testMode(d.Get(),api.Get(),mode);
        }
    }
    api.Reset(); d.Reset(); d3d.Reset(); DestroyWindow(window);
    puts("FSR offline passed");
}
