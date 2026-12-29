// Not part of test.bat: how long do ambient shading and edge smoothing take on the graphics card, and how far does the picture of one version
// differ from another one's? Runs without the game. tests\effects_gpu.bat builds each version as a DLL and starts this.
//   effects_gpu.exe <d3d9.dll or -> <rounds> <folder for pictures or -> <screenshot.png[,screenshot.png] or -> <first.dll> [second.dll ...]
// Environment: BENCH_MSAA=4 the game's own anti-aliasing, BENCH_VIEW=1 a view smaller than its target, BENCH_COPY=1 no readable scene depth,
// BENCH_MOTION=1 also how steady the shade is while the camera moves.
// With the game running on the same card both are disturbed: take turns.
// The versions take turns, so other work on the same card meets all of them. Ambient shading gets two built scenes (a room, a city), edge smoothing
// the screenshots: they must be taken without edge smoothing. Every version is compared with the first one, in steps of 1/255.
#define NOMINMAX
#include <windows.h>
#include <d3d9.h>
#include <wincodec.h>
#include <dbghelp.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "../src/render/effects.h"
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "windowscodecs.lib")

static IDirect3DDevice9* g_dev;
static void Die(const char* what, HRESULT hr = 0) { printf("stopped: %s (%08lX)\n", what, (unsigned long)hr); fflush(stdout); TerminateProcess(GetCurrentProcess(), 1); }
static void Must(HRESULT hr, const char* what) { if (FAILED(hr)) Die(what, hr); }
template <class T> static void Drop(T*& p) { if (p) p->Release(); p = nullptr; }

// ---- time stamps
constexpr int kStamps = 16, kSlots = 6;       // how much is in flight
struct Slot { IDirect3DQuery9* q[kStamps]{}; IDirect3DQuery9* done = nullptr; char kind[kStamps]{}; int n = 0; std::vector<float>* steps = nullptr; std::vector<float>* total = nullptr; bool busy = false; };
static Slot g_slot[kSlots]; static Slot* g_cur; static bool g_each; static UINT64 g_freq; static double g_busyMs;
static void Stamp(char kind) { if (g_cur && g_cur->n < kStamps) { g_cur->q[g_cur->n]->Issue(D3DISSUE_END); g_cur->kind[g_cur->n++] = kind; } }
static void Collect(Slot& s) {
    if (!s.busy) return; BOOL b; while (s.done->GetData(&b, sizeof b, D3DGETDATA_FLUSH) == S_FALSE) Sleep(0);
    UINT64 t[kStamps]; for (int i = 0; i < s.n; ++i) while (s.q[i]->GetData(&t[i], 8, D3DGETDATA_FLUSH) == S_FALSE) Sleep(0);
    if (s.steps) for (int i = 1; i < s.n; ++i) s.steps[i].push_back((float)((t[i] - t[i - 1]) * 1e6 / g_freq));
    if (s.total && s.n > 1) s.total->push_back((float)((t[s.n - 1] - t[0]) * 1e6 / g_freq));
    if (s.n > 1) g_busyMs += (t[s.n - 1] - t[0]) * 1e3 / g_freq;
    s.busy = false;
}
using Draw_t = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT); static Draw_t oDraw;
using Copy_t = HRESULT(WINAPI*)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*, const RECT*, D3DTEXTUREFILTERTYPE); static Copy_t oCopy;
using Target_t = HRESULT(WINAPI*)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*); static Target_t oTarget;
static HRESULT WINAPI Draw(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT a, UINT n) { HRESULT hr = oDraw(d, t, a, n); if (g_each) Stamp('d'); return hr; }
static HRESULT WINAPI Copy(IDirect3DDevice9* d, IDirect3DSurface9* s, const RECT* a, IDirect3DSurface9* t, const RECT* b, D3DTEXTUREFILTERTYPE f) { HRESULT hr = oCopy(d, s, a, t, b, f); if (g_each) Stamp('c'); return hr; }
static HRESULT WINAPI Target(IDirect3DDevice9* d, DWORD i, IDirect3DSurface9* s) { if (g_each && g_cur && g_cur->n == 1) Stamp('z'); return oTarget(d, i, s); }   // the depth copy comes before the first target
static void Hook(int slot, void* with, void** old) { void** vt = *(void***)g_dev; DWORD p; VirtualProtect(vt + slot, 4, PAGE_EXECUTE_READWRITE, &p); *old = vt[slot]; vt[slot] = with; VirtualProtect(vt + slot, 4, p, &p); }

// ---- pictures
static IWICImagingFactory* g_wic;
static std::vector<uint32_t> LoadPng(const char* path, UINT& w, UINT& h) {
    wchar_t p[MAX_PATH]; MultiByteToWideChar(CP_ACP, 0, path, -1, p, MAX_PATH); IWICBitmapDecoder* d; IWICBitmapFrameDecode* f; IWICFormatConverter* c;
    Must(g_wic->CreateDecoderFromFilename(p, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d), path); d->GetFrame(0, &f); g_wic->CreateFormatConverter(&c);
    c->Initialize(f, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom); c->GetSize(&w, &h);
    std::vector<uint32_t> px(w * h); c->CopyPixels(nullptr, w * 4, w * h * 4, (BYTE*)px.data()); c->Release(); f->Release(); d->Release(); return px;
}
static void SavePng(const std::string& path, const std::vector<uint32_t>& px, UINT w, UINT h) {
    wchar_t p[MAX_PATH]; MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, p, MAX_PATH); IWICStream* s; IWICBitmapEncoder* e; IWICBitmapFrameEncode* f; WICPixelFormatGUID g = GUID_WICPixelFormat32bppBGR;
    g_wic->CreateStream(&s); Must(s->InitializeFromFilename(p, GENERIC_WRITE), "picture file"); g_wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e); e->Initialize(s, WICBitmapEncoderNoCache);
    e->CreateNewFrame(&f, nullptr); f->Initialize(nullptr); f->SetSize(w, h); f->SetPixelFormat(&g);
    if (g == GUID_WICPixelFormat24bppBGR) { std::vector<BYTE> b(w * h * 3); for (UINT i = 0; i < w * h; ++i) for (int k = 0; k < 3; ++k) b[i * 3 + k] = (BYTE)(px[i] >> k * 8); f->WritePixels(h, w * 3, w * h * 3, b.data()); }
    else f->WritePixels(h, w * 4, w * h * 4, (BYTE*)px.data());
    f->Commit(); e->Commit(); f->Release(); e->Release(); s->Release();
}
static float Half(uint16_t h) { int e = h >> 10 & 31, m = h & 1023; float v = e ? std::ldexp(1 + m / 1024.0f, e - 15) : std::ldexp(m / 1024.0f, -14); return h & 0x8000 ? -v : v; }
constexpr UINT W = 2560, H = 1440; static struct { int x, y, w, h; } g_view = { 0, 0, W, H };
static std::vector<float> ReadBack(IDirect3DSurface9* s) {
    static IDirect3DSurface9* sys; if (!sys) Must(g_dev->CreateOffscreenPlainSurface(W, H, D3DFMT_A16B16G16R16F, D3DPOOL_SYSTEMMEM, &sys, nullptr), "read back");
    Must(g_dev->GetRenderTargetData(s, sys), "read back"); D3DLOCKED_RECT r; Must(sys->LockRect(&r, nullptr, D3DLOCK_READONLY), "read back");
    static std::vector<float> table; if (table.empty()) for (int i = 0; i < 65536; ++i) table.push_back(Half((uint16_t)i));
    std::vector<float> o(W * H * 3); for (UINT y = 0; y < H; ++y) { auto* p = (const uint16_t*)((const char*)r.pBits + y * r.Pitch); for (UINT x = 0; x < W; ++x) for (int k = 0; k < 3; ++k) o[(y * W + x) * 3 + k] = table[p[x * 4 + k]]; }
    sys->UnlockRect(); return o;
}
static uint32_t Color(const float* p, float gain = 1) { uint32_t c = 0; for (int k = 0; k < 3; ++k) c = c << 8 | (uint32_t)(std::clamp(p[k] * gain, 0.0f, 1.0f) * 255 + .5f); return c; }
static void Compare(const char* what, const std::vector<float>& a, const std::vector<float>& b, const std::string& picture) {
    double sum[3]{}, sign = 0; float most[3]{}; int over[4]{}; const float limit[4] = { .5f, 1, 2, 5 }; std::vector<uint32_t> px(picture.empty() ? 0 : W * H); UINT worst = 0; float top = 0;
    for (UINT i = 0; i < W * H; ++i) {
        float m = 0; for (int k = 0; k < 3; ++k) { float d = (std::min(b[i * 3 + k], 1.0f) - std::min(a[i * 3 + k], 1.0f)) * 255; sign += d; d = std::fabs(d); sum[k] += d; most[k] = std::max(most[k], d); m = std::max(m, d); }
        for (int k = 0; k < 4; ++k) over[k] += m > limit[k]; if (m > top) top = m, worst = i;
        if (!px.empty()) { int g = (int)std::min(m * 25, 255.0f); px[i] = g * 0x10101; }
    }
    printf("  %-24s mean R %.5f G %.5f B %.5f, largest R %.2f G %.2f B %.2f at %u,%u; brighter by %.5f; pixels off by more than 0.5: %.3f%%, 1: %.4f%%, 2: %.4f%%, 5: %.4f%%\n", what, sum[0] / (W * H), sum[1] / (W * H), sum[2] / (W * H),
           most[0], most[1], most[2], worst % W, worst / W, sign / 3 / (W * H), over[0] * 100.0 / (W * H), over[1] * 100.0 / (W * H), over[2] * 100.0 / (W * H), over[3] * 100.0 / (W * H));
    if (!px.empty()) SavePng(picture, px, W, H);
}

// ---- built scenes. Units and axes like in the game: 1 cm, x right, y up, z away.
struct V { float x, y, z; DWORD c; }; struct Scene { const char* name; std::vector<V> v; bool sun; float sunDir[3]; float eye[3], yaw, pitch; IDirect3DVertexBuffer9* vb = nullptr; };
static unsigned g_seed; static float Rnd(float a, float b) { g_seed = g_seed * 1664525u + 1013904223u; return a + (b - a) * (g_seed >> 8) / 16777215.0f; }
static DWORD Lit(float r, float g, float b, float l) { auto c = [&](float v) { return (DWORD)(std::clamp(v * l, 0.0f, 1.0f) * 255); }; return D3DCOLOR_XRGB(c(r), c(g), c(b)); }
static void Quad(Scene& s, const float (&p)[4][3], DWORD c) { for (int i : { 0, 1, 2, 0, 2, 3 }) s.v.push_back({ p[i][0], p[i][1], p[i][2], c }); }
static void Box(Scene& s, float x, float y, float z, float w, float h, float d, float turn, float r = .8f, float g = .8f, float b = .85f) {   // centre of the bottom, size, turned around y
    const float c = std::cos(turn), n = std::sin(turn); float p[8][3];
    for (int i = 0; i < 8; ++i) { float a = (i & 1 ? .5f : -.5f) * w, e = (i & 4 ? .5f : -.5f) * d; p[i][0] = x + a * c + e * n; p[i][1] = y + (i & 2 ? h : 0); p[i][2] = z - a * n + e * c; }
    const int f[6][4] = { { 0, 1, 3, 2 }, { 4, 5, 7, 6 }, { 0, 4, 6, 2 }, { 1, 5, 7, 3 }, { 2, 3, 7, 6 }, { 0, 1, 5, 4 } }; const float l[6] = { .55f, .75f, .9f, .45f, 1, .3f };
    for (int i = 0; i < 6; ++i) { float q[4][3]; for (int k = 0; k < 4; ++k) memcpy(q[k], p[f[i][k]], 12); Quad(s, q, Lit(r, g, b, l[i])); }
}
static void Ball(Scene& s, float x, float y, float z, float rx, float ry, float rz, float r, float g, float b) {
    constexpr int A = 28, B = 18; auto at = [&](int i, int j, float* o) { float a = i * 6.2831853f / A, e = (j - B / 2) * 3.1415927f / B; o[0] = x + rx * std::cos(a) * std::cos(e); o[1] = y + ry * std::sin(e); o[2] = z + rz * std::sin(a) * std::cos(e); };
    for (int i = 0; i < A; ++i) for (int j = 0; j < B; ++j) { float q[4][3]; at(i, j, q[0]); at(i + 1, j, q[1]); at(i + 1, j + 1, q[2]); at(i, j + 1, q[3]); Quad(s, q, Lit(r, g, b, .4f + .6f * j / B)); }
}
static void Person(Scene& s, float x, float y, float z, float turn) {
    const float c = std::cos(turn), n = std::sin(turn); auto part = [&](float a, float h, float e, float rx, float ry, float rz) { Ball(s, x + a * c + e * n, y + h, z - a * n + e * c, rx, ry, rz, .25f, .26f, .3f); };
    part(0, 168, 0, 11, 14, 12); part(0, 125, 0, 24, 34, 15); part(0, 92, 0, 19, 16, 14); for (float k : { -1.f, 1.f }) { part(k * 11, 60, 4 * k, 9, 34, 10); part(k * 11, 22, 8 * k, 7, 26, 8); part(k * 11, 4, 14 * k, 6, 5, 14); part(k * 29, 118, 8, 7, 24, 8); part(k * 22, 104, 26, 6, 7, 20); }
}
static Scene Room() {
    Scene s{ "room", {}, false, { 0, 1, 0 }, { -330, 165, -720 }, .22f, .10f }; g_seed = 7;
    Box(s, 0, -10, 0, 1600, 10, 1800, 0, .35f, .35f, .4f); Box(s, 0, 320, 0, 1600, 10, 1800, 0); Box(s, -605, 0, 0, 10, 320, 1800, 0, .5f, .9f, .2f); Box(s, 605, 0, 0, 10, 320, 1800, 0);
    Box(s, -350, 0, 805, 500, 320, 10, 0, .5f, .9f, .2f); Box(s, 350, 0, 805, 500, 320, 10, 0, .5f, .9f, .2f); Box(s, 0, 220, 805, 200, 100, 10, 0, .5f, .9f, .2f); Box(s, 0, 0, 1300, 900, 320, 10, 0);
    for (float z : { -300.f, 100.f, 500.f }) { Box(s, -420, 0, z, 60, 320, 60, 0); Box(s, 420, 0, z, 60, 320, 60, .1f); }
    for (int i = 0; i < 9; ++i) { Box(s, -500 + i * 125.f, 300, 0, 12, 20, 1700, 0); Box(s, 0, 306, -700 + i * 180.f, 1200, 14, 8, 0); }
    for (int i = 0; i < 5; ++i) { Box(s, 200, 70, -200 + i * 170.f, 160, 5, 75, .05f * i, .9f, .5f, .1f); for (float a : { -72.f, 72.f }) for (float b : { -32.f, 32.f }) Box(s, 200 + a, 0, -200 + i * 170.f + b, 4, 70, 4, 0); Box(s, 200, 75, -190 + i * 170.f, 50, 35, 4, .3f * i, .2f, .2f, .2f); Box(s, 90, 0, -200 + i * 170.f, 45, 45, 45, .4f + i); Box(s, 72, 45, -200 + i * 170.f, 6, 50, 45, .4f + i); }
    for (int i = 0; i < 26; ++i) Box(s, -595, 0, -800 + i * 60.f, 6, 320, 6, 0, .6f, .6f, .7f);
    for (int i = 0; i < 5; ++i) Box(s, -585, 40 + i * 14.f, 0, 5, 5, 1600, 0, .7f, .2f, .2f);
    for (int i = 0; i < 160; ++i) Box(s, Rnd(-560, 100), 0, Rnd(-500, 760), Rnd(3, 26), Rnd(.4f, 5), Rnd(3, 26), Rnd(0, 6), .9f, .9f, .95f);
    for (int i = 0; i < 24; ++i) Box(s, Rnd(-560, 0), 0, Rnd(-100, 700), Rnd(15, 60), Rnd(15, 90), Rnd(15, 60), Rnd(0, 6), .7f, .6f, .5f);
    Person(s, -180, 0, -330, .4f); Person(s, 30, 0, 420, 2.4f); Person(s, -60, 0, 560, 3); Person(s, -290, 0, 180, -1); return s;
}
static Scene City() {
    Scene s{ "city", {}, true, { .5f, .72f, -.48f }, { 0, 175, -900 }, -.12f, .13f }; g_seed = 11;
    float l = std::sqrt(.25f + .72f * .72f + .48f * .48f); for (float& v : s.sunDir) v /= l;
    Box(s, 0, -400, 0, 2600, 400, 2400, 0, .95f, .95f, .97f); for (float x : { -1295.f, 1295.f }) Box(s, x, 0, 0, 30, 60, 2400, 0); Box(s, 0, 0, 1190, 2600, 60, 30, 0);
    for (int i = 0; i < 34; ++i) { float x = Rnd(-1200, 1200), z = Rnd(-600, 1100), a = Rnd(-.3f, .3f); if (std::fabs(x) < 130 && z < -200) continue; float w = Rnd(40, 200), h = Rnd(30, 180), d = Rnd(40, 160); Box(s, x, 0, z, w, h, d, a); Box(s, x, h, z, w + 8, 6, d + 8, a, .8f, .3f, .1f); Box(s, x + w * .3f, h + 6, z, 25, 30, 25, a); }
    for (int i = 0; i < 9; ++i) Box(s, -900, 12 + i % 3 * 16.f, -900 + i / 3 * 700.f, 10, 10, 2200, .02f, .9f, .1f, .1f);
    for (int i = 0; i < 44; ++i) Box(s, -1285 + i * 60.f, 60, 1190, 3, 50, 3, 0); Box(s, 0, 108, 1190, 2600, 4, 4, 0); Box(s, 0, 84, 1190, 2600, 3, 3, 0);
    for (int i = 0; i < 12; ++i) Box(s, Rnd(-1000, 1000), 0, Rnd(0, 1100), 5, Rnd(200, 500), 5, 0, .3f, .3f, .3f);
    for (int i = 0; i < 260; ++i) { float x = Rnd(-14000, 14000), z = Rnd(2200, 26000), h = Rnd(100, 3800); if (z < 6000 && std::fabs(x) < 700) h = Rnd(0, 300); Box(s, x, -2400, z, Rnd(500, 1500), 2400 + h * .6f, Rnd(500, 1500), Rnd(-.2f, .2f), Rnd(.6f, .95f), Rnd(.6f, .95f), .9f);
        if (z < 7000) for (int k = 0; k < 14; ++k) Box(s, x + Rnd(-350, 350), h * .6f, z + Rnd(-350, 350), Rnd(40, 200), Rnd(30, 200), Rnd(40, 200), 0); }
    Person(s, 90, 0, -560, 1); Person(s, -260, 0, 100, 2); Person(s, 400, 0, 500, -1); return s;
}

using Pre_t = bool(__cdecl*)(const ub::ViewContext*); using Post_t = void(__cdecl*)(const ub::PostSceneContext*);
struct Version { std::string name; Pre_t pre; Post_t post; bool readable; };
static float Median(std::vector<float> v) { if (v.empty()) return 0; std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; }
static float Low(std::vector<float> v) { if (v.empty()) return 0; std::nth_element(v.begin(), v.begin() + v.size() / 5, v.end()); return v[v.size() / 5]; }

static void Where(size_t at) {
    char name[MAX_PATH] = "?"; HMODULE m = nullptr; if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (char*)at, &m)) return;
    GetModuleFileNameA(m, name, MAX_PATH); union { SYMBOL_INFO i; char room[600]; } s{}; s.i.SizeOfStruct = sizeof(SYMBOL_INFO); s.i.MaxNameLen = 400; DWORD64 off = 0; const bool found = SymFromAddr(GetCurrentProcess(), at, &off, &s.i);
    IMAGEHLP_LINE64 l{ sizeof l }; DWORD col; const bool line = SymGetLineFromAddr64(GetCurrentProcess(), at, &col, &l);
    printf("  %s + %zX %s + %llX %s:%lu\n", strrchr(name, '\\') + 1, at - (size_t)m, found ? s.i.Name : "", off, line ? l.FileName : "", line ? l.LineNumber : 0);
}
static LONG WINAPI Crashed(EXCEPTION_POINTERS* e) {
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME); SymInitialize(GetCurrentProcess(), nullptr, TRUE); printf("crashed: %08lX, address %zX\n", e->ExceptionRecord->ExceptionCode, (size_t)e->ExceptionRecord->ExceptionInformation[1]);
    Where((size_t)e->ExceptionRecord->ExceptionAddress); STACKFRAME64 f{}; CONTEXT c = *e->ContextRecord; f.AddrPC = { c.Eip, 0, AddrModeFlat }; f.AddrFrame = { c.Ebp, 0, AddrModeFlat }; f.AddrStack = { c.Esp, 0, AddrModeFlat };
    for (int i = 0; i < 12 && StackWalk64(IMAGE_FILE_MACHINE_I386, GetCurrentProcess(), GetCurrentThread(), &f, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr); ++i) Where((size_t)f.AddrPC.Offset);
    return EXCEPTION_EXECUTE_HANDLER;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0); SetUnhandledExceptionFilter(Crashed);
    if (argc < 6) { printf("see the first lines of tests\\effects_gpu.cpp\n"); return 2; }
    const int rounds = atoi(argv[2]); const std::string out = argv[3][0] == '-' ? "" : std::string(argv[3]) + "\\"; const int samples = getenv("BENCH_MSAA") ? atoi(getenv("BENCH_MSAA")) : 0;
    if (getenv("BENCH_VIEW")) g_view = { 160, 46, 2090, 1178 };
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); Must(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_wic)), "WIC");
    HMODULE m = LoadLibraryExA(argv[1][0] == '-' ? "d3d9.dll" : argv[1], nullptr, argv[1][0] == '-' ? 0 : LOAD_WITH_ALTERED_SEARCH_PATH); auto create = m ? (IDirect3D9*(WINAPI*)(UINT))GetProcAddress(m, "Direct3DCreate9") : nullptr; if (!create) Die("d3d9.dll", GetLastError());
    IDirect3D9* d3d = create(D3D_SDK_VERSION); if (!d3d) Die("Direct3DCreate9");
    UINT card = 0; D3DADAPTER_IDENTIFIER9 id{}; for (UINT i = 0; i < d3d->GetAdapterCount(); ++i) { d3d->GetAdapterIdentifier(i, 0, &id); if (id.VendorId == 0x1002) { card = i; break; } } d3d->GetAdapterIdentifier(card, 0, &id); printf("card: %s, %s\n", id.Description, argv[1]);
    HWND win = CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, "Static", "effects_gpu", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);       // never shown, nothing is presented
    D3DPRESENT_PARAMETERS pp{}; pp.Windowed = TRUE; pp.BackBufferWidth = pp.BackBufferHeight = 64; pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.SwapEffect = D3DSWAPEFFECT_DISCARD; pp.hDeviceWindow = win; pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    Must(d3d->CreateDevice(card, D3DDEVTYPE_HAL, win, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &g_dev), "CreateDevice");
    { D3DCAPS9 c; g_dev->GetDeviceCaps(&c); printf("pixel shaders up to %lu instructions\n", c.MaxPixelShader30InstructionSlots); }
    IDirect3DQuery9* fq; Must(g_dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &fq), "time stamps"); fq->Issue(D3DISSUE_END); while (fq->GetData(&g_freq, 8, D3DGETDATA_FLUSH) == S_FALSE) Sleep(0);
    for (Slot& s : g_slot) { for (auto*& q : s.q) Must(g_dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q), "time stamps"); g_dev->CreateQuery(D3DQUERYTYPE_EVENT, &s.done); }
    std::vector<Version> ver;
    for (int i = 5; i < argc; ++i) { HMODULE d = LoadLibraryExA(argv[i], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH); if (!d) Die(argv[i], GetLastError()); std::string n = argv[i]; n = n.substr(0, n.find_last_of("\\/")); n = n.substr(n.find_last_of("\\/") + 1); for (Version& o : ver) if ((void*)o.pre == (void*)GetProcAddress(d, "Pre")) Die("the same version twice"); ver.push_back({ n, (Pre_t)GetProcAddress(d, "Pre"), (Post_t)GetProcAddress(d, "Post"), GetProcAddress(d, "ReadableDepth") != nullptr && !samples && !getenv("BENCH_COPY") }); }
    Hook(81, (void*)Draw, (void**)&oDraw); Hook(34, (void*)Copy, (void**)&oCopy); Hook(37, (void*)Target, (void**)&oTarget);

    // The game's own depth is a texture of format D24S8, with MSAA a plain surface. Versions with MakeDepthReadable() turn the texture into INTZ.
    IDirect3DSurface9 *color, *depths[2]{}, *final, *resolved; IDirect3DTexture9* colorTex; const D3DMULTISAMPLE_TYPE ms = (D3DMULTISAMPLE_TYPE)samples;
    Must(g_dev->CreateRenderTarget(W, H, D3DFMT_A16B16G16R16F, ms, 0, FALSE, &color, nullptr), "scene picture");
    if (samples) Must(g_dev->CreateDepthStencilSurface(W, H, D3DFMT_D24S8, ms, 0, FALSE, &depths[0], nullptr), "scene depth");
    else for (int i = 0; i < 2; ++i) { IDirect3DTexture9* t; Must(g_dev->CreateTexture(W, H, 1, D3DUSAGE_DEPTHSTENCIL, i ? (D3DFORMAT)MAKEFOURCC('I', 'N', 'T', 'Z') : D3DFMT_D24S8, D3DPOOL_DEFAULT, &t, nullptr), "scene depth"); t->GetSurfaceLevel(0, &depths[i]); t->Release(); }
    Must(g_dev->CreateRenderTarget(W, H, D3DFMT_A16B16G16R16F, D3DMULTISAMPLE_NONE, 0, FALSE, &final, nullptr), "finished picture"); Must(g_dev->CreateTexture(W, H, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F, D3DPOOL_DEFAULT, &colorTex, nullptr), "scene texture"); colorTex->GetSurfaceLevel(0, &resolved);
    std::vector<Scene> scenes; scenes.push_back(Room()); scenes.push_back(City());
    for (Scene& s : scenes) { void* p; UINT n = (UINT)(s.v.size() * sizeof(V)); Must(g_dev->CreateVertexBuffer(n, D3DUSAGE_WRITEONLY, D3DFVF_XYZ | D3DFVF_DIFFUSE, D3DPOOL_MANAGED, &s.vb, nullptr), "scene"); s.vb->Lock(0, 0, &p, 0); memcpy(p, s.v.data(), n); s.vb->Unlock(); }
    std::vector<IDirect3DTexture9*> shots; std::vector<std::string> shotName;
    for (std::string l = argv[4]; !l.empty(); ) { size_t c = l.find(','); std::string f = l.substr(0, c); l = c == std::string::npos ? "" : l.substr(c + 1); if (f == "-") break; UINT w, h; auto px = LoadPng(f.c_str(), w, h); if (w != W || h != H) Die("a screenshot is not 2560x1440");
        IDirect3DTexture9 *t; Must(g_dev->CreateTexture(W, H, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr), "screenshot"); D3DLOCKED_RECT r; t->LockRect(0, &r, nullptr, 0); for (UINT y = 0; y < H; ++y) memcpy((char*)r.pBits + y * r.Pitch, &px[y * W], W * 4); t->UnlockRect(0); shots.push_back(t); shotName.push_back(f.substr(f.find_last_of("\\/") + 1)); }

    {   // the hardest picture for the edge search: every kind of crossing, step and thin line in random blocks
        g_seed = 5; IDirect3DTexture9* t; Must(g_dev->CreateTexture(W, H, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr), "random picture"); D3DLOCKED_RECT r; t->LockRect(0, &r, nullptr, 0); std::vector<uint32_t> px(W * H, 0xFF404040);
        for (int i = 0; i < 60000; ++i) { int x = (int)Rnd(0, W), y = (int)Rnd(0, H), w = (int)Rnd(1, 40), h = (int)Rnd(1, 4); if (i & 1) std::swap(w, h); const float g = Rnd(0, 1); const int lean = i % 5 ? 0 : (int)Rnd(2, 12); const DWORD c = Lit(g, g, g, 1);
            for (int b = 0; b < h; ++b) for (int a = 0; a < w; ++a) { int X = x + a + (lean && h > w ? b / lean : 0), Y = y + b + (lean && w >= h ? a / lean : 0); if (X < (int)W && Y < (int)H) px[Y * W + X] = c; } }
        for (UINT y = 0; y < H; ++y) memcpy((char*)r.pBits + y * r.Pitch, &px[y * W], W * 4); t->UnlockRect(0); shots.push_back(t); shotName.push_back("random blocks"); }

    auto plain = [&] { g_dev->SetVertexShader(nullptr); g_dev->SetPixelShader(nullptr); g_dev->SetRenderState(D3DRS_LIGHTING, FALSE); g_dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE); g_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE); g_dev->SetRenderState(D3DRS_COLORWRITEENABLE, 15); };
    auto drawScene = [&](const Scene& s, float move, bool readable) {
        plain(); g_dev->SetRenderTarget(0, color); g_dev->SetDepthStencilSurface(depths[readable]); g_dev->SetRenderState(D3DRS_ZENABLE, TRUE); g_dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE); g_dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        g_dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0xFFB0C8FF, 1, 0); const float cy = std::cos(s.yaw), sy = std::sin(s.yaw), cp = std::cos(s.pitch), sp = std::sin(s.pitch);
        const float right[3] = { cy, 0, -sy }, up[3] = { sy * sp, cp, cy * sp }, fwd[3] = { sy * cp, -sp, cy * cp }; float eye[3]; for (int k = 0; k < 3; ++k) eye[k] = s.eye[k] + fwd[k] * move; D3DMATRIX v{}, p{}, w{}; w._11 = w._22 = w._33 = w._44 = v._44 = 1;
        for (int k = 0; k < 3; ++k) { v.m[k][0] = right[k]; v.m[k][1] = up[k]; v.m[k][2] = fwd[k]; v.m[3][0] -= right[k] * eye[k]; v.m[3][1] -= up[k] * eye[k]; v.m[3][2] -= fwd[k] * eye[k]; }
        p._11 = 1; p._22 = (float)W / H; p._33 = 1; p._34 = 1; p._43 = -10; g_dev->SetTransform(D3DTS_WORLD, &w); g_dev->SetTransform(D3DTS_VIEW, &v); g_dev->SetTransform(D3DTS_PROJECTION, &p);
        const D3DVIEWPORT9 vp{ (DWORD)g_view.x, (DWORD)g_view.y, (DWORD)g_view.w, (DWORD)g_view.h, 0, 1 }; g_dev->SetViewport(&vp);
        g_dev->SetTexture(0, nullptr); g_dev->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE); g_dev->SetStreamSource(0, s.vb, 0, sizeof(V)); g_dev->DrawPrimitive(D3DPT_TRIANGLELIST, 0, (UINT)s.v.size() / 3); g_dev->StretchRect(color, nullptr, resolved, nullptr, D3DTEXF_NONE);
        ub::ViewContext c{}; c.dev = g_dev; c.sceneColorTex = colorTex; c.sceneColorSurf = color; c.bufW = W; c.bufH = H; c.rtX = g_view.x; c.rtY = g_view.y; c.rtW = g_view.w; c.rtH = g_view.h; c.proj00 = 1; c.proj11 = (float)W / H; c.depthA = -10; c.depthB = 1; c.hasSun = s.sun; c.isMSAA = samples > 1;
        for (int k = 0; k < 3; ++k) { c.sunDirView[0] = (k ? c.sunDirView[0] : 0) + right[k] * s.sunDir[k]; c.sunDirView[1] = (k ? c.sunDirView[1] : 0) + up[k] * s.sunDir[k]; c.sunDirView[2] = (k ? c.sunDirView[2] : 0) + fwd[k] * s.sunDir[k]; } return c;
    };
    auto drawShot = [&](size_t i) {
        plain(); g_dev->SetRenderTarget(0, final); g_dev->SetDepthStencilSurface(nullptr); g_dev->SetRenderState(D3DRS_ZENABLE, FALSE); g_dev->SetTexture(0, shots[i]); for (auto s : { D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER }) g_dev->SetSamplerState(0, s, D3DTEXF_POINT);
        g_dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1); g_dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE); g_dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        const float q[4][6] = { { -.5f, -.5f, 0, 1, 0, 0 }, { W - .5f, -.5f, 0, 1, 1, 0 }, { -.5f, H - .5f, 0, 1, 0, 1 }, { W - .5f, H - .5f, 0, 1, 1, 1 } }; g_dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, 24); g_dev->SetTexture(0, nullptr); g_dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        ub::PostSceneContext c{}; c.dev = g_dev; c.targetSurf = final; c.targetFmt = D3DFMT_A16B16G16R16F; c.targetW = W; c.targetH = H; c.x = g_view.x; c.y = g_view.y; c.w = g_view.w; c.h = g_view.h; return c;
    };
    const size_t cases = scenes.size() + shots.size(); auto caseName = [&](size_t c) { return c < scenes.size() ? std::string("ambient, ") + scenes[c].name : "edges, " + shotName[c - scenes.size()]; };
    std::vector<std::vector<std::vector<float>>> total(cases, std::vector<std::vector<float>>(ver.size())); std::vector<std::vector<std::vector<std::vector<float>>>> steps(cases, std::vector<std::vector<std::vector<float>>>(ver.size(), std::vector<std::vector<float>>(kStamps)));
    int slot = 0;
    auto once = [&](size_t c, size_t v, bool each, bool keep) {
        Slot& s = g_slot[slot++ % kSlots]; Collect(s); s.n = 0; s.steps = keep && each ? steps[c][v].data() : nullptr; s.total = keep && !each ? &total[c][v] : nullptr; g_dev->BeginScene();
        if (c < scenes.size()) { auto x = drawScene(scenes[c], 0, ver[v].readable); g_cur = &s; Stamp('b'); g_each = each; ver[v].pre(&x); } else { auto x = drawShot(c - scenes.size()); g_cur = &s; Stamp('b'); g_each = each; ver[v].post(&x); }
        g_each = false; if (!each) Stamp('e'); g_cur = nullptr; g_dev->EndScene(); s.done->Issue(D3DISSUE_END); s.busy = true;
    };
    // the pictures, which also makes the driver compile everything
    for (size_t c = 0; c < cases; ++c) {
        printf("%s\n", caseName(c).c_str()); std::vector<float> first, clean;
        for (float move : { 0.0f, 37.0f }) {
            if (c >= scenes.size() && move > 0) break;
            for (size_t v = 0; v < ver.size(); ++v) {
                g_dev->BeginScene(); IDirect3DSurface9* t;
                if (c < scenes.size()) { auto x = drawScene(scenes[c], move, ver[v].readable); if (!v) clean = ReadBack(resolved); if (!ver[v].pre(&x)) printf("  %s did not draw\n", ver[v].name.c_str()); t = color; if (samples > 1) { g_dev->StretchRect(color, nullptr, resolved, nullptr, D3DTEXF_NONE); t = resolved; } }
                else { auto x = drawShot(c - scenes.size()); if (!v) clean = ReadBack(final); ver[v].post(&x); t = final; }
                g_dev->EndScene(); auto now = ReadBack(t); std::string pic = out.empty() || move > 0 ? "" : out + (c < scenes.size() ? scenes[c].name : "shot" + std::to_string(c - scenes.size())) + "_" + ver[v].name;
                if (!v) Compare("the effect itself", clean, now, ""); else Compare((ver[v].name + " against " + ver[0].name).c_str(), first, now, pic.empty() ? "" : pic + "_diff.png");
                if (!pic.empty()) { std::vector<uint32_t> px(W * H); for (UINT i = 0; i < W * H; ++i) px[i] = Color(&now[i * 3]); SavePng(pic + ".png", px, W, H); }
                if (!v) first = now;
            }
        }
    }
    if (getenv("BENCH_MOTION")) {   // the camera walks 1.5 cm per picture: how much does the shade of a pixel jump away from its neighbours in time?
        printf("\nin motion: shade of a pixel against the mean of the picture before and after, in steps of 255\n");
        for (Scene& s : scenes) for (Version& v : ver) {
            std::vector<float> last[2]; double sum = 0; int over[3]{}, n = 0; std::vector<int> count(4096);
            for (int i = 0; i < 14; ++i) {
                g_dev->BeginScene(); auto x = drawScene(s, i * 1.5f, v.readable); g_dev->EndScene(); auto a = ReadBack(resolved); g_dev->BeginScene(); v.pre(&x); if (samples > 1) g_dev->StretchRect(color, nullptr, resolved, nullptr, D3DTEXF_NONE); g_dev->EndScene(); auto b = ReadBack(samples > 1 ? resolved : color);
                std::vector<float> shade(W * H); for (UINT k = 0; k < W * H; ++k) shade[k] = a[k * 3 + 1] > .05f ? b[k * 3 + 1] / a[k * 3 + 1] * 255 : 255;
                if (i > 1) for (UINT k = 0; k < W * H; ++k) { const float d = std::fabs(last[1][k] - .5f * (last[0][k] + shade[k])); sum += d; ++n; over[0] += d > 2; over[1] += d > 4; over[2] += d > 8; count[std::min((int)(d * 64), 4095)]++; }
                last[0] = std::move(last[1]); last[1] = std::move(shade);
            }
            int k = 4095; for (long long seen = 0; k > 0 && (seen += count[k]) < n / 1000; --k) {}
            printf("  %-6s %-10s mean %.4f, one of 1000 above %.2f, more than 2: %.3f%%, 4: %.4f%%, 8: %.4f%%\n", s.name, v.name.c_str(), sum / n, k / 64.0, over[0] * 100.0 / n, over[1] * 100.0 / n, over[2] * 100.0 / n);
        }
    }
    if (rounds > 0) {
        for (int i = 0; i < 6; ++i) for (size_t c = 0; c < cases; ++c) for (size_t v = 0; v < ver.size(); ++v) once(c, v, i & 1, false);
        for (Slot& s : g_slot) Collect(s); Sleep(1500); g_busyMs = 0;                                     // DXVK swaps in the optimised pipelines in the background
        for (int i = 0; i < 40; ++i) for (size_t c = 0; c < cases; ++c) once(c, i % ver.size(), false, false);
        const ULONGLONG t0 = GetTickCount64();
        for (size_t c = 0; c < cases; ++c) for (int i = 0; i < rounds && GetTickCount64() - t0 < 4200; ++i) for (size_t k = 0; k < ver.size(); ++k) once(c, (k + i) % ver.size(), i % 3 == 2, true);
        for (Slot& s : g_slot) Collect(s);
        printf("\nmicroseconds on the graphics card, %d rounds, %.0f ms measured, %llu ms in all. Medians (in brackets: the fastest fifth), steps: z depth copy, c copy, d draw\n", rounds, g_busyMs, GetTickCount64() - t0);
        for (size_t c = 0; c < cases; ++c) { printf("%s\n", caseName(c).c_str()); for (size_t v = 0; v < ver.size(); ++v) {
            printf("  %-12s %6.1f (%5.1f)  %+6.1f |", ver[v].name.c_str(), Median(total[c][v]), Low(total[c][v]), Median(total[c][v]) - Median(total[c][0])); for (int i = 1; i < kStamps && !steps[c][v][i].empty(); ++i) printf(" %5.1f", Median(steps[c][v][i])); printf("\n"); } }
    }
    fflush(stdout); TerminateProcess(GetCurrentProcess(), 0);
}
