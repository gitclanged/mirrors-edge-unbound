// Optional, outside test.bat. Build x86 with tests/stubs.cpp and user32.lib.
// Pass an absolute path to the mod's DXVK d3d9.dll. No game, UI or Present.
#include "../src/render/reflections.cpp"
#include <chrono>
#include <cstdio>
#include <vector>

namespace {
IDirect3DDevice9* device;
constexpr Size screen{2560, 1440};
using Clock = std::chrono::steady_clock;
void Check(HRESULT hr) {
    if (FAILED(hr)) { std::printf("D3D failure %08lx\n", hr); std::exit(1); }
}
UINT64 Read(IDirect3DQuery9* query) {
    UINT64 value{};
    HRESULT hr;
    do { hr = query->GetData(&value, sizeof value, D3DGETDATA_FLUSH); } while (hr == S_FALSE);
    Check(hr);
    return value;
}
void Make(Texture& t, Size size, D3DFORMAT format) {
    t.table = 0x1DBF59C;
    Check(device->CreateTexture(size.w, size.h, 1, D3DUSAGE_RENDERTARGET, format, D3DPOOL_DEFAULT, &t.texture, nullptr));
}

struct Case {
    alignas(8) char owner[0xD8]{}, resource[0x64]{};
    Texture a{}, b{};
    Surface s{};
    Size size{};
    int setting{};
    void Init(bool pair, int m, D3DFORMAT fmt) {
        setting = m;
        Size asset = pair ? Size{512, 256} : Size{1280, 720};
        At<unsigned>(owner, 0xB8) = pair ? 2 : 0;
        At<Size>(owner, 0xBC) = asset;
        At<void*>(resource, 0x4C) = owner;
        At<void*>(resource, 0x34) = &s.read;
        At<void*>(resource, 0x50) = &a.flags;
        Make(a, asset, fmt);
        if (pair) Make(b, asset, fmt);
        s = {0x1DBEBDC, 1, nullptr, &a, nullptr, pair ? &b : &a, nullptr, resource + 0x50};
        Check(s.write->texture->GetSurfaceLevel(0, &s.level));
        auto start = Clock::now();
        Resize(owner, resource, device, screen, screen, m);
        double us = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
        size = At<Size>(owner, 0xBC);
        if (size != Target(asset, screen, screen, m)) { puts("resize failed"); std::exit(1); }
        printf("  %ux%u mode %d first call %.2f us\n", size.w, size.h, m, us);
    }
    void Swap() {
        if (s.write == s.read) return;
        std::swap(s.read, s.write);
        At<void*>(resource, 0x50) = &s.read->flags;
        s.level->Release();
        Check(s.write->texture->GetSurfaceLevel(0, &s.level));
    }
    void Close() {
        Forget(resource);
        s.level->Release();
        a.texture->Release();
        if (b.texture) b.texture->Release();
    }
};

// Fixed-function gradient into FP16, sample into the capture, read the
// central quarter in screen coordinates. Geometry, lighting and AO excluded.
void Quad(IDirect3DSurface9* output, Size size, IDirect3DTexture9* input, float coverage = 1) {
    Check(device->SetTexture(0, nullptr));
    Check(device->SetRenderTarget(0, output));
    Check(device->SetTexture(0, input));
    Check(device->SetTextureStageState(0, D3DTSS_COLOROP, input ? D3DTOP_SELECTARG1 : D3DTOP_SELECTARG2));
    float lo = .5f - coverage * .5f, hi = 1 - lo;
    float x = lo * size.w - .5f, y = lo * size.h - .5f, r = hi * size.w - .5f, b = hi * size.h - .5f;
    struct V { float x, y, z, w; DWORD color; float u, v; };
    float u = hi * size.w / screen.w, v = hi * size.h / screen.h;
    V vs[] = {{x,y,0,1,0xFFEE1133,lo,lo}, {r,y,0,1,0xFF117799,u,lo},
              {x,b,0,1,0xFF221199,lo,v}, {r,b,0,1,0xFFEEEEFF,u,v}};
    Check(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vs, sizeof(V)));
}
double Median(std::vector<double>& v) {
    std::sort(v.begin(), v.end());
    return v[v.size()/2];
}
void Run(bool pair, D3DFORMAT fmt, UINT64 frequency) {
    printf("%s fmt %d\n", pair ? "monitor" : "facade", int(fmt));
    Texture scene{};
    Make(scene, screen, D3DFMT_A16B16G16R16F);
    // The mod runs only after the full scene buffer exists.
    Case cases[3];
    for (int i = 0; i < 3; ++i) cases[i].Init(pair, i, fmt);
    IDirect3DSurface9 *color, *back;
    Check(scene.texture->GetSurfaceLevel(0, &color));
    Check(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back));
    constexpr int warm = 24, samples = 151, batch = 6;
    struct Timing { IDirect3DQuery9* q[4]{}; int index; };
    Timing slots[batch]{};
    for (auto& slot : slots) for (auto& q : slot.q) Check(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q));
    std::vector<double> us[3][4];
    Check(device->BeginScene());
    for (int n = 0; n < (samples + warm) * 3 + batch; ++n) {
        Timing& slot = slots[n % batch];
        if (n >= batch + warm * 3) {
            UINT64 t[4];
            for (int j = 3; j >= 0; --j) t[j] = Read(slot.q[j]);
            for (int j = 0; j < 4; ++j)
                us[slot.index][j].push_back(double(t[j == 3 ? 3 : j+1] - t[j == 3 ? 0 : j]) * 1e6 / double(frequency));
        }
        if (n >= (samples + warm) * 3) continue;
        slot.index = (n + n / 3) % 3;
        auto& c = cases[slot.index];
        auto stamp = [&](int i) { Check(slot.q[i]->Issue(D3DISSUE_END)); };
        stamp(0);
        Quad(color, c.size, nullptr, 1);
        stamp(1);
        Quad(c.s.level, c.size, scene.texture);
        c.Swap();
        stamp(2);
        Quad(color, screen, c.s.read->texture, .5f);
        stamp(3);
    }
    Check(device->EndScene());
    Check(device->SetTexture(0, nullptr));
    Check(device->SetRenderTarget(0, back));
    for (auto& c : cases) {
        auto& v = us[c.setting];
        auto start = Clock::now();
        for (int n = 0; n < 20000; ++n) {
            D3DSURFACE_DESC d{};
            Check(color->GetDesc(&d));
            Resize(c.owner, c.resource, device, {d.Width, d.Height}, screen, c.setting);
        }
        double cpu = std::chrono::duration<double, std::micro>(Clock::now() - start).count() / 20000;
        printf("  mode %d, us median fill %.2f resolve %.2f sample %.2f total %.2f, CPU size check %.4f us\n",
               c.setting, Median(v[0]), Median(v[1]), Median(v[2]), Median(v[3]), cpu);
        c.Close();
    }
    for (auto& slot : slots) for (auto q : slot.q) q->Release();
    back->Release();
    color->Release();
    scene.texture->Release();
}
}

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    auto dll = LoadLibraryExA(argv[1], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    auto create = dll ? reinterpret_cast<decltype(&Direct3DCreate9)>(GetProcAddress(dll, "Direct3DCreate9")) : nullptr;
    auto d3d = create ? create(D3D_SDK_VERSION) : nullptr;
    if (!d3d) return 1;
    D3DADAPTER_IDENTIFIER9 id{};
    Check(d3d->GetAdapterIdentifier(0, 0, &id));
    puts(id.Description);
    HWND window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"Static", L"", WS_POPUP,
                                  0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
    if (!window) return 1;
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.BackBufferWidth = pp.BackBufferHeight = 64;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = window;
    Check(d3d->CreateDevice(0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &device));
    IDirect3DQuery9* freq;
    Check(device->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &freq));
    Check(freq->Issue(D3DISSUE_END));
    UINT64 hz = Read(freq);
    freq->Release();
    for (int i = 0; i < 3; ++i) {
        Check(device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1));
        Check(device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE));
        Check(device->SetRenderState(D3DRS_ZENABLE, FALSE));
        Check(device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_ANISOTROPIC));
        Check(device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR));
        Check(device->SetSamplerState(0, D3DSAMP_MAXANISOTROPY, 16));
        Run(i == 1, i == 2 ? D3DFMT_A16B16G16R16F : D3DFMT_A8R8G8B8, hz);
        Check(device->Reset(&pp));
    }
    device->Release();
    d3d->Release();
    DestroyWindow(window);
    puts("reset passed");
}
