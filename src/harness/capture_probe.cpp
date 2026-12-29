// Test runs only (UNBOUND_Harness_Captures=1): every picture of a soldier's surroundings is drawn twice in the same frame, once with all objects and
// once with those that FastSmallPictures leaves in, and both are compared pixel by pixel. CapturesSame=1 draws it with all objects both times,
// 2 without any object the second time, which has to show up as a difference.
#include "../core/core.h"
#include <cstdio>
#include <cstring>
#include <d3d9.h>

namespace {
using Probe_t = void(__fastcall*)(char*, void*, void*); Probe_t oProbe; int g_same, g_n, g_different, g_worst; long g_pixels;
constexpr int kMost = 64; uint32_t g_pic[2][kMost * kMost * 4]; char g_what[2][64];
bool Read(char* probe, int k, UINT& w, UINT& h, UINT& size) {
    char* target = ub::At<char*>(probe, 0xC4); char* res = target ? ub::At<char*>(target, 0xB4) : nullptr; char* rhi = res ? ub::At<char*>(res, 0x14) : nullptr; if (!rhi) return false;
    IDirect3DDevice9* dev = ub::Global<IDirect3DDevice9*>(0x2079CCC); auto* tex = *(IDirect3DTexture9**)(rhi - 4); IDirect3DSurface9 *s = nullptr, *mem = nullptr; bool ok = false; D3DSURFACE_DESC d; D3DLOCKED_RECT r;
    if (dev && tex && SUCCEEDED(tex->GetSurfaceLevel(0, &s)) && SUCCEEDED(s->GetDesc(&d)) && d.Width <= kMost && d.Height <= kMost && SUCCEEDED(dev->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &mem, nullptr))
        && SUCCEEDED(dev->GetRenderTargetData(s, mem)) && SUCCEEDED(mem->LockRect(&r, nullptr, D3DLOCK_READONLY))) {
        w = d.Width; h = d.Height; size = d.Format == D3DFMT_A16B16G16R16F ? 8 : 4; for (UINT y = 0; y < h; ++y) memcpy((char*)g_pic[k] + y * w * size, (char*)r.pBits + y * r.Pitch, w * size);
        mem->UnlockRect(); ok = true; sprintf_s(g_what[k], "%ux%u format %d", w, h, d.Format);
    }
    if (mem) mem->Release(); if (s) s->Release(); return ok;
}
void __fastcall Probe(char* self, void* edx, void* renderer) {
    if (ub::At<int>(self, 0xC0) || ub::At<int>(self, 0xD0) || !ub::At<int>(self, 0xC4)) return oProbe(self, edx, renderer);
    char keep[0xC0]; memcpy(keep, self + 0x20, sizeof keep); UINT w = 0, h = 0, size = 0; const int was = ub::Shared().smallPictures;
    ub::Shared().smallPictures = 0; oProbe(self, edx, renderer); const bool a = Read(self, 0, w, h, size);
    memcpy(self + 0x20, keep, sizeof keep); ub::Shared().smallPictures = g_same == 1 ? 0 : g_same == 2 ? 2 : 1; oProbe(self, edx, renderer); const bool b = Read(self, 1, w, h, size); ub::Shared().smallPictures = was;
    if (!a || !b) { static bool said; if (!said) ub::Log("captures: cannot read the picture"); said = true; return; }
    int off = 0, worst = 0; const uint8_t *x = (uint8_t*)g_pic[0], *y = (uint8_t*)g_pic[1]; long sum = 0;
    for (UINT i = 0; i < w * h; ++i) { int d = 0; for (UINT c = 0; c < size; ++c) { const int e = x[i * size + c] - y[i * size + c]; d = d < (e < 0 ? -e : e) ? (e < 0 ? -e : e) : d; sum += x[i * size + c]; } off += d != 0; worst = worst < d ? d : worst; }
    ++g_n; g_pixels += w * h; g_different += off; g_worst = g_worst < worst ? worst : g_worst;
    if (off || g_n <= 3 || g_n % 50 == 0) ub::Log("captures: %d of %u pixels differ, by up to %d of 255 (%s, mean byte %.1f); all in all %d of %ld pixels in %d pictures, up to %d", off, w * h, worst, g_what[0], (double)sum / (w * h * size), g_different, g_pixels, g_n, g_worst);
}
bool Early() {
    if (!ub::CfgBool("Harness", "Captures", false)) return true;
    g_same = ub::CfgInt("Harness", "CapturesSame", 0); return ub::HookSlot(0x1CA2D3C, 0, 0xF9E8F0, (void*)Probe, (void**)&oProbe, "surroundings of a soldier");
}
}
UB_MODULE(captureProbe, "CaptureProbe", Early, nullptr, nullptr, nullptr);
