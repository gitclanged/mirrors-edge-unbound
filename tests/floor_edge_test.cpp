// link: d3d9.lib d3dcompiler.lib user32.lib
// Run the actual trace on a flat green floor meeting a green wall. The red
// margin around the view represents unrelated colour and depth in the buffer.
#define NOMINMAX
#include <d3d9.h>
#include <d3dcompiler.h>
#include <DirectXPackedVector.h>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <wrl/client.h>

namespace {
using Microsoft::WRL::ComPtr;
using DirectX::PackedVector::XMConvertFloatToHalf;
using DirectX::PackedVector::XMConvertHalfToFloat;
struct Pixel { unsigned short r, g, b, z; };
struct Vertex { float x, y, z, w, u, v; };
void Check(HRESULT hr) { assert(SUCCEEDED(hr)); }

void Floor(IDirect3DDevice9* d, int width, float fov, float pitch) {
    constexpr int height = 180, pad = 12;
    constexpr auto fmt = D3DFMT_A16B16G16R16F;
    const int w = width + 2*pad, h = height + 2*pad;
    const float fx = .5f / tanf(fov * 3.14159265f / 360), fy = fx * width / height;
    const float c = cosf(pitch), s = sinf(pitch);
    // The bottom ray hits the floor halfway to the wall in view Z.
    const float wall = 220 / (c * (.5f - 1.f/height) / fy - s);
    ComPtr<IDirect3DTexture9> scene;
    Check(d->CreateTexture(w,h,1,0,fmt,D3DPOOL_MANAGED,&scene,nullptr));
    D3DLOCKED_RECT bits;
    Check(scene->LockRect(0,&bits,nullptr,0));
    for (int y = 0; y < h; ++y) {
        auto row = reinterpret_cast<Pixel*>(static_cast<char*>(bits.pBits) + y * bits.Pitch);
        float down = c * ((y - pad + .5f) / height - .5f) / fy - s;
        float z = down > 0 ? std::min(wall, 110 / down) : wall;
        for (int x = 0; x < w; ++x) {
            bool in = x >= pad && x < w-pad && y >= pad && y < h-pad;
            row[x] = {XMConvertFloatToHalf(in ? 0.f : 1.f), XMConvertFloatToHalf(in ? .5f : 0.f),
                      0, XMConvertFloatToHalf(in ? z : 1.f)};
        }
    }
    Check(scene->UnlockRect(0));
    Check(d->SetTexture(0,scene.Get()));
    const float params[] = {1.f/w, 1.f/h, 1.f/width, 1.f/height,
        float(width)/w, float(height)/h, float(pad)/w, float(pad)/h,
        fx, -fy, .5f, .5f, 0, c, s, 1780, pad, pad, 440, 760};
    Check(d->SetPixelShaderConstantF(0,params,5));
    ComPtr<IDirect3DSurface9> half, copy;
    Check(d->CreateRenderTarget(width/2,height/2,fmt,D3DMULTISAMPLE_NONE,0,FALSE,&half,nullptr));
    Check(d->CreateOffscreenPlainSurface(width/2,height/2,fmt,D3DPOOL_SYSTEMMEM,&copy,nullptr));
    Check(d->SetRenderTarget(0,half.Get()));
    const Vertex tri[] = {{-.5f,-.5f,0,1,0,0},{width-.5f,-.5f,0,1,2,0},{-.5f,height-.5f,0,1,0,2}};
    Check(d->BeginScene());
    Check(d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,1,tri,sizeof(Vertex)));
    Check(d->EndScene());
    Check(d->GetRenderTargetData(half.Get(),copy.Get()));
    Check(copy->LockRect(&bits,nullptr,D3DLOCK_READONLY));
    auto confidence = [&](int x, int fromBottom) {
        auto row = reinterpret_cast<const Pixel*>(static_cast<const char*>(bits.pBits) +
                                                  (height/2-1-fromBottom) * bits.Pitch);
        assert(row[x].r == 0 && fabsf(2 * XMConvertHalfToFloat(row[x].g) - XMConvertHalfToFloat(row[x].z)) < .001f);
        return XMConvertHalfToFloat(row[x].z);
    };
    for (int y = 0; y < 8; ++y) assert(confidence(width/4,y) > .75f);
    if (pitch == 0) {
        // At level pitch a hit stays in the receiver's column and cannot
        // leave the picture sideways. No column may lose its reflection.
        for (int x = 0; x < width/2; ++x)
            assert(fabsf(confidence(x,0) - confidence(width/4,0)) < .01f);
    } else if (pitch < 0) {
        // Looking down moves hits outwards. Follow the lost ones into a
        // smooth fade that ends within 6% of the width after the last loss.
        for (int side = 0; side < 2; ++side) {
            float last = 0, middle = confidence(width/4,0);
            int lost = 0, whole = 0;
            for (int x = 0; x < width/4; ++x) {
                float now = confidence(side ? width/2-1-x : x, 0);
                assert(now >= last - .01f && now - last < .35f);
                if (now < .01f) lost = x + 1;
                if (now < middle - .02f) whole = x + 1;
                last = now;
            }
            assert(lost > 0 && whole > lost && whole - lost <= .06f * width / 2 + 2);
        }
    } else {
        // Looking up moves both hits inwards even at the two bottom corners.
        assert(confidence(0,0) > .3f && confidence(width/2-1,0) > .3f);
    }
    Check(copy->UnlockRect());
}
}

int main() {
    ComPtr<ID3DBlob> code;
    Check(D3DCompileFromFile(L"src/render/shaders/floor_trace.hlsl", nullptr, nullptr, "main",
                             "ps_3_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, nullptr));
    ComPtr<IDirect3D9> api;
    api.Attach(Direct3DCreate9(D3D_SDK_VERSION));
    HWND window = CreateWindowA("STATIC", "", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    ComPtr<IDirect3DDevice9> d;
    if (!api || !window || FAILED(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING,&pp,&d))) {
        puts("floor trace compiled, no D3D9 device for edge draws");
        if (window) DestroyWindow(window);
        return 0;
    }
    ComPtr<IDirect3DPixelShader9> shader;
    Check(d->CreatePixelShader(static_cast<const DWORD*>(code->GetBufferPointer()),&shader));
    Check(d->SetPixelShader(shader.Get()));
    Check(d->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1));
    Check(d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE));
    Check(d->SetRenderState(D3DRS_ZENABLE,FALSE));
    Check(d->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR));
    Check(d->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR));
    Check(d->SetSamplerState(0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP));
    Check(d->SetSamplerState(0,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP));
    for (int width : {240,288,320,420,640})
        for (float fov : {75.f,90.f,120.f}) Floor(d.Get(),width,fov,0);
    Floor(d.Get(),320,90,.2f);
    Floor(d.Get(),640,90,-.1f);
    shader.Reset();
    d.Reset();
    DestroyWindow(window);
    puts("floor trace passed bottom, side, hit fade and view boundary checks");
}
