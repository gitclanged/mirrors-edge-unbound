// Test runs only: saves exactly what the game rendered, before Windows shows it.
// UNBOUND_Harness_Burst=<file> BurstFrom=<game s> BurstCount=<n>: n pictures in a row at half size in grey, to count pixels that blink.
// BurstStep=<s>: pairs of neighbouring pictures instead, one pair every so many game seconds.
// BurstCrop="x y w h": pack up to 64 unscaled crops on the GPU and read back only after the last picture.
// UNBOUND_Harness_Jumps=<file> JumpsFrom=<game s> JumpsTo=<game s>: compares every picture with the one before, in grey at half size, and saves both whenever a
// solid patch of 8x8 pixels changes at once (JumpsAll=1: every picture, at most 400): something came or went from one picture to the next. Moving edges are thinner than that.
// Set UNBOUND_Harness_Shots=<folder>. Signalling the event "unbound_shot_<pid>" saves the next presented picture as shot<N>.bmp.
// ShotMirror=1 saves the planar texture before the glass or LCD material instead.
#include "../core/paths.h"
#include "../core/core.h"
#include "../render/present.h"
#include <cstdio>
#include <vector>

namespace {
ub::paths::Path g_dir; HANDLE g_event; int g_n;

void Save(IDirect3DDevice9* d, IDirect3DSurface9* bb) {
    D3DSURFACE_DESC s; bb->GetDesc(&s);
    // Optional linear scRGB samples for comparing highlights above SDR white.
    // Write the sidecar before the BMP that signals completion to the harness.
    if (s.Format == D3DFMT_A16B16G16R16F && ub::CfgBool("Harness", "ShotFloat", false)) {
        IDirect3DSurface9* raw = nullptr;
        D3DLOCKED_RECT lock{};
        if (SUCCEEDED(d->CreateOffscreenPlainSurface(s.Width, s.Height, s.Format, D3DPOOL_SYSTEMMEM, &raw, nullptr)) &&
            SUCCEEDED(d->GetRenderTargetData(bb, raw)) && SUCCEEDED(raw->LockRect(&lock, nullptr, D3DLOCK_READONLY))) {
            ub::paths::Path path;
            _snwprintf_s(path, _TRUNCATE, L"%ls\\shot%d.fp16", g_dir, g_n);
            if (FILE* f = _wfopen(path, L"wb")) {
                for (UINT y = 0; y < s.Height; ++y) fwrite((char*)lock.pBits + y * lock.Pitch, 8 * s.Width, 1, f);
                fclose(f);
            }
            raw->UnlockRect();
        }
        if (raw) raw->Release();
    }
    IDirect3DSurface9 *flat = nullptr, *mem = nullptr;
    if ((s.MultiSampleType != D3DMULTISAMPLE_NONE || s.Format != D3DFMT_A8R8G8B8) && SUCCEEDED(d->CreateRenderTarget(s.Width, s.Height, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &flat, nullptr))) {
        d->StretchRect(bb, nullptr, flat, nullptr, D3DTEXF_NONE); s.Format = D3DFMT_A8R8G8B8;      // the back buffer may have 16 bits per colour
    }
    D3DLOCKED_RECT r;
    if (SUCCEEDED(d->CreateOffscreenPlainSurface(s.Width, s.Height, s.Format, D3DPOOL_SYSTEMMEM, &mem, nullptr)) && SUCCEEDED(d->GetRenderTargetData(flat ? flat : bb, mem))
        && SUCCEEDED(mem->LockRect(&r, nullptr, D3DLOCK_READONLY))) {
        ub::paths::Path p; _snwprintf_s(p, _TRUNCATE, L"%ls\\shot%d.bmp", g_dir, g_n++);
        if (FILE* f = _wfopen(p, L"wb")) {
            DWORD row = s.Width * 4, size = row * s.Height;
            BITMAPFILEHEADER h{ 0x4D42, 54 + size, 0, 0, 54 }; BITMAPINFOHEADER b{ 40, (LONG)s.Width, -(LONG)s.Height, 1, 32, BI_RGB, size, 0, 0, 0, 0 };
            fwrite(&h, sizeof h, 1, f); fwrite(&b, sizeof b, 1, f);
            for (UINT y = 0; y < s.Height; ++y) fwrite((char*)r.pBits + y * r.Pitch, row, 1, f);
            fclose(f); ub::Log("picture %s, %ux%u, format %d, samples %d", ub::paths::Utf8(p).text, s.Width, s.Height, s.Format, s.MultiSampleType);
        }
        mem->UnlockRect();
    } else ub::Log("picture failed, format %d", s.Format);
    if (mem) mem->Release(); if (flat) flat->Release();
}
// ---- pictures in a row
ub::paths::Path g_burst; float g_from, g_step; int g_count; std::vector<uint8_t> g_grey; std::vector<float> g_times; IDirect3DSurface9 *g_half, *g_copy; UINT g_w, g_h;
float GameTime() { char* w = ub::Global<char*>(0x1FFBCA4); char* l = w ? ub::At<char*>(w, 0x50) : nullptr; char** a = l ? ub::At<char**>(l, 0x3C) : nullptr; return a && a[0] ? ub::At<float>(a[0], 0xC34) : 0; }
void Burst(IDirect3DDevice9* d, IDirect3DSurface9* bb) {
    float t = GameTime(); if (t < g_from || t > g_from + 60) return;
    static float next; static int pair; if (g_step > 0 && t < next && pair != 1) return;         // BurstStep: two neighbours every so many game seconds
    if (g_step > 0 && (pair ^= 1)) next = t + g_step;
    static RECT crop;
    static UINT cols;
    if (!g_half) {
        D3DSURFACE_DESC s; bb->GetDesc(&s);
        UINT width = g_w = s.Width / 2, height = g_h = s.Height / 2;
        char arg[80]; ub::CfgStr("Harness", "BurstCrop", "", arg, sizeof arg);
        if (*arg) {
            UINT x, y;
            if (sscanf_s(arg, "%u %u %u %u", &x, &y, &g_w, &g_h) != 4 || !g_w || !g_h ||
                g_count < 1 || g_count > 64 || x >= s.Width || y >= s.Height ||
                g_w > s.Width - x || g_h > s.Height - y) { g_burst[0] = 0; return; }
            crop = {LONG(x), LONG(y), LONG(x + g_w), LONG(y + g_h)};
            cols = 8;
            width = g_w * cols;
            height = g_h * ((g_count + cols - 1) / cols);
        }
        if (FAILED(d->CreateRenderTarget(width, height, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &g_half, nullptr)) ||
            FAILED(d->CreateOffscreenPlainSurface(width, height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &g_copy, nullptr))) {
            if (g_half) { g_half->Release(); g_half = nullptr; }
            g_burst[0] = 0;
            return;
        }
        if (!g_w || !g_h || g_count <= 0 || size_t(g_count) > g_grey.max_size() / g_w / g_h) {
            g_burst[0] = 0; g_half->Release(); g_copy->Release(); g_half = g_copy = nullptr; return;
        }
        try {
            g_grey.reserve(size_t(g_w) * g_h * g_count);
            g_times.reserve(g_count);
        } catch (const std::exception&) {
            g_burst[0] = 0; g_half->Release(); g_copy->Release(); g_half = g_copy = nullptr;
            static ub::MemoryWarning low; low("burst capture"); return;
        }
    }
    auto tile = [](UINT i) {
        UINT x = i % cols * g_w, y = i / cols * g_h;
        return RECT{LONG(x), LONG(y), LONG(x + g_w), LONG(y + g_h)};
    };
    RECT dst = cols ? tile((UINT)g_times.size()) : RECT{};
    if (FAILED(d->StretchRect(bb, cols ? &crop : nullptr, g_half, cols ? &dst : nullptr, cols ? D3DTEXF_NONE : D3DTEXF_LINEAR))) {
        g_burst[0] = 0; g_half->Release(); g_copy->Release(); return;
    }
    g_times.push_back(t);
    if (cols && (int)g_times.size() < g_count) return;
    D3DLOCKED_RECT r;
    if (FAILED(d->GetRenderTargetData(g_half, g_copy)) || FAILED(g_copy->LockRect(&r, nullptr, D3DLOCK_READONLY))) {
        g_burst[0] = 0; g_half->Release(); g_copy->Release(); return;
    }
    for (int i = 0; i < (cols ? g_count : 1); ++i) {
        RECT src = cols ? tile(i) : RECT{};
        size_t at = g_grey.size(); g_grey.resize(at + (size_t)g_w * g_h);
        for (UINT y = 0; y < g_h; ++y) {
            const uint8_t* p = (uint8_t*)r.pBits + (y + src.top) * r.Pitch + 4 * src.left;
            uint8_t* o = &g_grey[at + (size_t)y * g_w];
            for (UINT x = 0; x < g_w; ++x, p += 4) o[x] = (uint8_t)((p[0] + 2 * p[1] + p[2]) >> 2);
        }
    }
    g_copy->UnlockRect();
    if ((int)g_times.size() < g_count) return;
    if (FILE* f = _wfopen(g_burst, L"wb")) { int h[3] = { (int)g_w, (int)g_h, g_count }; fwrite(h, sizeof h, 1, f); fwrite(g_times.data(), 4, g_times.size(), f); fwrite(g_grey.data(), 1, g_grey.size(), f); fclose(f); }
    ub::Log("burst: %d pictures from %.3f to %.3f s", g_count, g_times.front(), g_times.back()); g_burst[0] = 0; std::vector<uint8_t>().swap(g_grey); g_half->Release(); g_copy->Release();
}
// ---- things that come or go from one picture to the next
ub::paths::Path g_jumps; float g_jumpsFrom, g_jumpsTo; bool g_all; FILE* g_jumpFile; std::vector<uint8_t> g_last, g_now; int g_seen, g_saved;
void Jumps(IDirect3DDevice9* d, IDirect3DSurface9* bb) {
    float t = GameTime(); if (t < g_jumpsFrom || (t > g_jumpsTo && !g_jumpFile)) return;
    if (t > g_jumpsTo) { fclose(g_jumpFile); g_jumpFile = nullptr; g_jumps[0] = 0; ub::Log("jumps: %d pictures compared, %d pairs saved", g_seen, g_saved); return; }
    if (!g_half) {
        D3DSURFACE_DESC s; bb->GetDesc(&s); g_w = s.Width / 2; g_h = s.Height / 2;
        if (FAILED(d->CreateRenderTarget(g_w, g_h, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &g_half, nullptr)) || FAILED(d->CreateOffscreenPlainSurface(g_w, g_h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &g_copy, nullptr)) || !(g_jumpFile = _wfopen(g_jumps, L"wb"))) { g_jumps[0] = 0; return; }
        try {
            g_now.resize(size_t(g_w) * g_h);
            g_last.reserve(g_now.size());
        } catch (const std::exception&) {
            fclose(g_jumpFile); g_jumpFile = nullptr;
            g_jumps[0] = 0; g_half->Release(); g_copy->Release(); g_half = g_copy = nullptr;
            static ub::MemoryWarning low; low("frame comparison"); return;
        }
        int h[2] = { (int)g_w, (int)g_h }; fwrite(h, sizeof h, 1, g_jumpFile);
    }
    D3DLOCKED_RECT r; d->StretchRect(bb, nullptr, g_half, nullptr, D3DTEXF_LINEAR);
    if (FAILED(d->GetRenderTargetData(g_half, g_copy)) || FAILED(g_copy->LockRect(&r, nullptr, D3DLOCK_READONLY))) return;
    for (UINT y = 0; y < g_h; ++y) { const uint8_t* p = (uint8_t*)r.pBits + y * r.Pitch; uint8_t* o = &g_now[(size_t)y * g_w]; for (UINT x = 0; x < g_w; ++x, p += 4) o[x] = (uint8_t)((p[0] + 2 * p[1] + p[2]) >> 2); }
    g_copy->UnlockRect(); ++g_seen;
    if (g_last.size() == g_now.size()) {
        int cells = 0, cx = 0, cy = 0;
        for (UINT y = 0; y + 8 <= g_h; y += 4) for (UINT x = 0; x + 8 <= g_w; x += 4) {
            int least = 255; for (UINT j = 0; j < 8 && least > 14; ++j) for (UINT i = 0; i < 8; ++i) { int v = abs(g_now[(size_t)(y + j) * g_w + x + i] - g_last[(size_t)(y + j) * g_w + x + i]); if (v < least) least = v; }
            if (least > 14) { ++cells; cx = x; cy = y; }
        }
        if ((g_all || (cells && cells < 1500)) && g_saved < 400) { ++g_saved; float f = t; int c[3] = { cells, cx, cy }; fwrite(&f, 4, 1, g_jumpFile); fwrite(c, sizeof c, 1, g_jumpFile); fwrite(g_last.data(), 1, g_last.size(), g_jumpFile); fwrite(g_now.data(), 1, g_now.size(), g_jumpFile); }
    }
    g_last = g_now;
}
using MirrorFn = void(__thiscall*)(void*, void*);
MirrorFn originalMirror;
void __fastcall SaveMirror(void* probe, void*, void* renderer) {
    originalMirror(probe, renderer);
    if (WaitForSingleObject(g_event, 0) != WAIT_OBJECT_0) return;
    auto owner = ub::At<void*>(probe, 0x10);
    auto resource = owner ? ub::At<void*>(owner, 0xB4) : nullptr;
    auto handle = resource ? ub::At<void**>(resource, 0x34) : nullptr;
    auto tex = handle && *handle ? ub::At<IDirect3DTexture9*>(*handle, 8) : nullptr;
    auto dev = ub::Global<IDirect3DDevice9*>(0x2079CCC);
    IDirect3DSurface9* level = nullptr;
    if (dev && tex && SUCCEEDED(tex->GetSurfaceLevel(0, &level))) {
        Save(dev, level);
        level->Release();
    }
}
bool Early() {
    ub::Shared().wantsShots = ub::WantsShots;
    ub::Shared().saveShot = ub::SaveShot;
    ub::paths::Diagnostic(g_jumps, "Jumps"); g_jumpsFrom = ub::CfgFloat("Harness", "JumpsFrom", 8); g_jumpsTo = ub::CfgFloat("Harness", "JumpsTo", 20); g_all = ub::CfgBool("Harness", "JumpsAll", false);
    ub::paths::Diagnostic(g_burst, "Burst"); g_from = ub::CfgFloat("Harness", "BurstFrom", 14); g_count = ub::CfgInt("Harness", "BurstCount", 90); g_step = ub::CfgFloat("Harness", "BurstStep", 0);
    ub::paths::Diagnostic(g_dir, "Shots");
    if (!g_dir[0]) return true;
    char n[64]; _snprintf_s(n, sizeof n, _TRUNCATE, "unbound_shot_%lu", GetCurrentProcessId());
    g_event = CreateEventA(nullptr, FALSE, FALSE, n);
    if (g_event && ub::CfgBool("Harness", "ShotMirror", false))
        return ub::HookSlot(0x1CA2D68, 4, 0xF9BC80, (void*)SaveMirror, (void**)&originalMirror, "shot mirror");
    return true;
}
} // namespace
bool ub::WantsShots() { return g_event != nullptr || g_burst[0] || g_jumps[0]; }
void ub::SaveShot(IDirect3DDevice9* d, IDirect3DSurface9* bb) { if (g_jumps[0]) Jumps(d, bb); else if (g_burst[0]) Burst(d, bb); if (!originalMirror && g_event && WaitForSingleObject(g_event, 0) == WAIT_OBJECT_0) Save(d, bb); }
UB_MODULE(shot, "Shots", Early, nullptr, nullptr, nullptr);
