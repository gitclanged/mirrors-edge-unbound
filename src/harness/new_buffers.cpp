// Test runs only (UNBOUND_Harness_NewBuffers=1): who creates vertex and index buffers while the game runs? Counts them by the calls that led there.
#include "../core/core.h"
#include <d3d9.h>
#include <map>
#include <vector>
#include <algorithm>
#include <string>
#include <cstdio>
namespace {
struct Seen { int n = 0; double bytes = 0, us = 0; unsigned least = ~0u, most = 0; };
std::map<std::string, Seen> g_seen; CRITICAL_SECTION g_lock; double g_from; unsigned g_frames; bool g_on;
bool Return(uintptr_t a) {                                                  // an address in the game's code right behind a call?
    if (a < 0x401010 || a >= 0x1A8C000) return false; const uint8_t* p = (const uint8_t*)a;
    if (p[-5] == 0xE8) { const uintptr_t to = a + *(int*)(p - 4); return to > 0x401000 && to < 0x1A8C000; }
    return (p[-2] == 0xFF && (p[-1] & 0xF8) == 0xD0) || (p[-3] == 0xFF && (p[-2] & 0xF8) == 0x50) || (p[-6] == 0xFF && (p[-5] & 0xF8) == 0x90);
}
void Note(char kind, unsigned bytes, DWORD usage, D3DPOOL pool, const void* stack, double us) {
    char k[400]; int n = sprintf_s(k, "%c usage %lX pool %d thread %s", kind, usage, pool, GetCurrentThreadId() == ub::Global<DWORD>(0x1FFB1EC) ? "render" : "other"); int found = 0;
    const uintptr_t* s = (const uintptr_t*)stack; for (int i = 0; i < 400 && found < 9; ++i) if (Return(s[i])) { n += sprintf_s(k + n, sizeof k - n, " < %X", (unsigned)s[i]); ++found; }
    EnterCriticalSection(&g_lock);
    try {
        Seen& e = g_seen[k]; ++e.n; e.bytes += bytes; e.us += us; e.least = std::min(e.least, bytes); e.most = std::max(e.most, bytes);
    } catch (const std::exception&) {
        LeaveCriticalSection(&g_lock);
        static ub::MemoryWarning low; low("buffer trace"); return;
    }
    LeaveCriticalSection(&g_lock);
}
using VB_t = HRESULT(WINAPI*)(IDirect3DDevice9*, UINT, DWORD, DWORD, D3DPOOL, IDirect3DVertexBuffer9**, HANDLE*); VB_t oVB;
using IB_t = HRESULT(WINAPI*)(IDirect3DDevice9*, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DIndexBuffer9**, HANDLE*); IB_t oIB;
HRESULT WINAPI VB(IDirect3DDevice9* d, UINT n, DWORD u, DWORD fvf, D3DPOOL p, IDirect3DVertexBuffer9** o, HANDLE* h) { const double t = ub::Now(); HRESULT r = oVB(d, n, u, fvf, p, o, h); if (g_on) Note('V', n, u, p, &h + 1, (ub::Now() - t) * 1e6); return r; }
HRESULT WINAPI IB(IDirect3DDevice9* d, UINT n, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DIndexBuffer9** o, HANDLE* h) { const double t = ub::Now(); HRESULT r = oIB(d, n, u, f, p, o, h); if (g_on) Note('I', n, u, p, &h + 1, (ub::Now() - t) * 1e6); return r; }
// The same for big pictures (UNBOUND_Harness_NewPictures=1): every one over 4 MB is logged at once, with the time and the calls that led there.
void Big(const char* what, unsigned w, unsigned h, D3DFORMAT f, DWORD usage, const void* stack, double t) {
    if ((double)w * h < 1e6) return; char k[400]; int n = sprintf_s(k, "%s %ux%u format %u usage %lX", what, w, h, (unsigned)f, usage); const uintptr_t* s = (const uintptr_t*)stack;
    for (int i = 0, found = 0; i < 500 && found < 10; ++i) if (Return(s[i])) { n += sprintf_s(k + n, sizeof k - n, " < %X", (unsigned)s[i]); ++found; }
    ub::Log("new picture, %.2f ms: %s", (ub::Now() - t) * 1000, k);
}
using Tex_t = HRESULT(WINAPI*)(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9**, HANDLE*); Tex_t oTex;
using Surf_t = HRESULT(WINAPI*)(IDirect3DDevice9*, UINT, UINT, D3DFORMAT, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9**, HANDLE*); Surf_t oRT, oDS;
using Reset_t = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*); Reset_t oReset;
HRESULT WINAPI Tex(IDirect3DDevice9* d, UINT w, UINT h, UINT m, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DTexture9** o, HANDLE* s) { const double t = ub::Now(); HRESULT r = oTex(d, w, h, m, u, f, p, o, s); Big("texture", w, h, f, u, &s + 1, t); return r; }
HRESULT WINAPI RT(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE a, DWORD q, BOOL b, IDirect3DSurface9** o, HANDLE* s) { const double t = ub::Now(); HRESULT r = oRT(d, w, h, f, a, q, b, o, s); Big("target", w, h, f, a, &s + 1, t); return r; }
HRESULT WINAPI DS(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE a, DWORD q, BOOL b, IDirect3DSurface9** o, HANDLE* s) { const double t = ub::Now(); HRESULT r = oDS(d, w, h, f, a, q, b, o, s); Big("depth", w, h, f, a, &s + 1, t); return r; }
HRESULT WINAPI Reset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* p) { const double t = ub::Now(); HRESULT r = oReset(d, p); ub::Log("device reset, %.1f ms, %ux%u", (ub::Now() - t) * 1000, p->BackBufferWidth, p->BackBufferHeight); return r; }
bool g_wanted, g_pictures;
bool Early() { g_wanted = ub::CfgBool("Harness", "NewBuffers", false); g_pictures = ub::CfgBool("Harness", "NewPictures", false); InitializeCriticalSection(&g_lock); return true; }
void PostTick(float) {
    if (void* v = ub::Global<void*>(0x2079CCC); g_pictures && v) {
        g_pictures = false; const uintptr_t t = *(uintptr_t*)v; ub::HookSlot(t, 16 * 4, 0, (void*)Reset, (void**)&oReset, "device reset"); ub::HookSlot(t, 23 * 4, 0, (void*)Tex, (void**)&oTex, "new textures");
        ub::HookSlot(t, 28 * 4, 0, (void*)RT, (void**)&oRT, "new targets"); ub::HookSlot(t, 29 * 4, 0, (void*)DS, (void**)&oDS, "new depth");
    }
    if (!g_wanted) return; static int phase; static double t0; void* d = ub::Global<void*>(0x2079CCC); const double now = ub::Now();
    if (!phase && d) { ub::HookSlot(*(uintptr_t*)d, 26 * 4, 0, (void*)VB, (void**)&oVB, "new vertex buffers"); ub::HookSlot(*(uintptr_t*)d, 27 * 4, 0, (void*)IB, (void**)&oIB, "new index buffers"); phase = 1; t0 = now; }
    if (phase >= 1) ++g_frames;
    if (phase == 1 && now - t0 > ub::CfgFloat("Harness", "NewBuffersAfter", 14)) { phase = 2; g_on = true; g_frames = 0; g_from = now; }
    if (phase == 2 && now - g_from > 4) {
        phase = 3; g_on = false;
        std::vector<std::pair<std::string, Seen>> v;
        EnterCriticalSection(&g_lock);
        try { v.assign(g_seen.begin(), g_seen.end()); }
        catch (const std::exception&) {
            LeaveCriticalSection(&g_lock);
            static ub::MemoryWarning low; low("buffer report"); return;
        }
        LeaveCriticalSection(&g_lock);
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second.n > b.second.n; }); ub::Log("new buffers in %u pictures:", g_frames);
        for (size_t i = 0; i < v.size() && i < 14; ++i) { Seen& s = v[i].second; ub::Log("  %.2f per picture, %u to %u bytes, %.1f us each: %s", (double)s.n / g_frames, s.least, s.most, s.us / s.n, v[i].first.c_str()); }
    }
}
}
UB_MODULE(newBuffers, "HarnessNewBuffers", Early, nullptr, nullptr, PostTick);
