// The compact counter still draws straight into the finished picture. Detail copies one cached panel per frame.
#include "../core/core.h"
#include "../render/present.h"
#include "counter_panel.h"
#include "counter_run.h"
#pragma comment(lib, "gdi32.lib")


namespace {
std::atomic<unsigned> g_switch; // low bit = on, higher bits change on menu apply/cancel
bool g_center, g_detail, g_countsPieces;
int (*g_countPieces)();
std::atomic<bool> g_detailsReady{};
char g_title[256], g_note[256], g_recordPath[3 * ub::paths::capacity];
float g_ms[4096], g_sorted[4096]; unsigned g_n; double g_last, g_since; int g_frames, g_fps, g_low;

void Digit(IDirect3DDevice9* d, IDirect3DSurface9* s, int n, int x, int y, int h, D3DCOLOR c) {
    static const uint8_t on[10] = { 0x77, 0x24, 0x5D, 0x6D, 0x2E, 0x6B, 0x7B, 0x25, 0x7F, 0x6F };       // top, upper left, upper right, middle, lower left, lower right, bottom
    int w = h * 5 / 9, t = std::max(2, h / 8), m = (h - t) / 2;
    const RECT r[7] = { { x, y, x + w, y + t }, { x, y, x + t, y + m + t }, { x + w - t, y, x + w, y + m + t }, { x, y + m, x + w, y + m + t },
                        { x, y + m, x + t, y + h }, { x + w - t, y + m, x + w, y + h }, { x, y + h - t, x + w, y + h } };
    for (int i = 0; i < 7; ++i) if (on[n] >> i & 1) d->ColorFill(s, &r[i], c);
}
void Number(IDirect3DDevice9* d, IDirect3DSurface9* s, int v, int right, int y, int h, D3DCOLOR c) {
    int step = h * 5 / 9 + std::max(2, h / 6), x = right - h * 5 / 9;
    do { Digit(d, s, v % 10, x, y, h, c); v /= 10; x -= step; } while (v);
}
void Compact(IDirect3DDevice9* d, IDirect3DSurface9* s) {
    double now = ub::Now(); if (g_last > 0) g_ms[g_n++ % 4096] = (float)((now - g_last) * 1000);
    g_last = now; ++g_frames;
    if (now - g_since > .25) {
        if (g_since > 0) g_fps = (int)(g_frames / (now - g_since) + .5);
        g_frames = 0; g_since = now;
        unsigned n = 0; float sum = 0; for (; n < std::min(g_n, 4096u) && sum < 2000; ++n) sum += g_sorted[n] = g_ms[(g_n - 1 - n) % 4096];
        if (n > 20) { unsigned worst = std::max(1u, n / 100); std::nth_element(g_sorted, g_sorted + worst, g_sorted + n, std::greater<float>()); float t = 0; for (unsigned i = 0; i < worst; ++i) t += g_sorted[i]; g_low = t > 0 ? (int)(1000 * worst / t + .5) : 0; }
    }
    D3DSURFACE_DESC q; if (FAILED(s->GetDesc(&q))) return;
    int h = std::max(14, (int)q.Height / 40), pad = h / 2, right = (int)q.Width - pad, w = 4 * (h * 5 / 9 + h / 6);
    if (g_center) right = ((int)q.Width + w) / 2;
    RECT box{ right - w - pad / 2, pad / 2, right + pad / 2, pad + h + h * 7 / 10 + pad }; d->ColorFill(s, &box, 0xFF101010);
    Number(d, s, std::min(g_fps, 9999), right, pad, h, 0xFFFFFFFF); Number(d, s, std::min(g_low, 9999), right, pad + h + pad / 2, h * 6 / 10, 0xFFFFB040);
}

ub::Counter g_steps;
std::atomic<int> g_pieces{-1};
std::atomic<float> g_game; // only the game thread can safely follow world pointers
constexpr float kLevelStart = 1;
float LevelClock() {    // game thread
    char* world = ub::Global<char*>(0x1FFBCA4); char* level = world ? ub::At<char*>(world, 0x50) : nullptr; char** actors = level ? ub::At<char**>(level, 0x3C) : nullptr;
    return actors && actors[0] ? ub::At<float>(actors[0], 0xC34) : 0;
}
float (*g_clock)() = LevelClock; // tests bring their own
void CountTick(float) {
    if (!ub::WantsCounter() && !*g_recordPath) return;
    g_steps += 1;
    g_game.store(g_clock(), std::memory_order_relaxed);
    static double sampled;
    double now = ub::Now();
    if (now - sampled >= .2) {
        g_pieces.store(g_countPieces ? g_countPieces() : -1, std::memory_order_relaxed);
        sampled = now;
    }
}

// Present calls this even without a backbuffer or overlay. The standalone panel samples
// the clock in its own callback, so let it (or the delay probe) go first.
panel::Recorder* g_recorder;
decltype(ub::Shared().onPresent) g_previous;
void Record(IDirect3DDevice9* device, bool after) {
    if (g_previous) g_previous(device, after);
    if (!after) g_recorder->Put({ub::Now(), g_game.load(), g_steps.n.load(), g_pieces.load()});
}

// Same extension probe as precision.cpp, including the case where the requested backend failed.
bool Vulkan(IDirect3DDevice9* d) {
    static constexpr GUID ext = {0x65b55086, 0xe3e3, 0x4c3e, {0xb3,0xa0,0x86,0x81,0x5c,0xce,0x2c,0x4c}};
    IDirect3D9* api;
    if (FAILED(d->GetDirect3D(&api))) return false;
    IUnknown* dxvk = nullptr;
    api->QueryInterface(ext, (void**)&dxvk);
    api->Release();
    if (!dxvk) return false;
    dxvk->Release();
    return true;
}

struct SurfaceCache {
    IDirect3DDevice9* device;
    IDirect3DSurface9 *system, *front, *back;
    D3DSURFACE_DESC desc;
    panel::Atlas atlas;
    panel::History history;
    panel::Numbers numbers;
    panel::Reading reading, latest;
    int nextRow, band;
    bool visible, started;

    void Release() {
        if (system) system->Release();
        if (front) front->Release();
        if (back) back->Release();
        system = front = back = nullptr;
        device = nullptr;
        atlas.data.reset();
    }
    void Restart() {
        started = visible = false;
        nextRow = atlas.l.h;
    }
    bool Create(IDirect3DDevice9* d, D3DSURFACE_DESC q) {
        Release();
        device = d; desc = q;
        if (!atlas.Make(q.Width, q.Height, g_center, g_title, Vulkan(d), q.Format, g_countsPieces, g_note)) return false;
        auto& l = atlas.l;
        if (FAILED(d->CreateOffscreenPlainSurface(l.w, l.h, q.Format, D3DPOOL_SYSTEMMEM, &system, nullptr))) return false;
        for (auto p : {&front, &back})
            if (FAILED(d->CreateRenderTarget(l.w, l.h, q.Format, D3DMULTISAMPLE_NONE, 0, FALSE, p, nullptr))) return false;
        Restart();
        return true;
    }

    bool Draw(IDirect3DDevice9* d, IDirect3DSurface9* picture) {
        D3DSURFACE_DESC q;
        if (FAILED(picture->GetDesc(&q))) return true;
        if (device != d || desc.Width != q.Width || desc.Height != q.Height || desc.Format != q.Format) {
            if (!Create(d, q)) return false;
        }
        if (!system) return true; // unavailable until Reset or a different picture
        if (g_game.load(std::memory_order_relaxed) < kLevelStart) { Restart(); return true; }
        const auto& l = atlas.l;
        double now = ub::Now();
        unsigned tick = g_steps.n.load(std::memory_order_relaxed);
        if (!started) {
            history.Start(now, tick);
            started = true;
            return true;
        }
        // If the rate suddenly falls, finish the current snapshot before accepting a new one.
        bool defer = false;
        if (history.Sample(now, tick, g_pieces.load(std::memory_order_relaxed), latest) && nextRow == l.h) {
            reading = latest;
            numbers.Format(reading);
            if (!g_countsPieces) numbers.value[panel::Pieces][0] = 0;
            // About 128 KiB per upload at high rates. At low rates finish in half a sampling period.
            int parts = std::max(1, int(reading.fps * .125));
            band = std::max(128 * 1024 / (l.w * atlas.bytes), (l.h + parts - 1) / parts);
            nextRow = 0;
            // Keep the statistics pass and first upload on separate frames when there's time.
            defer = parts > 1;
        }
        if (!defer && nextRow < l.h) {
            RECT r{0, nextRow, l.w, std::min(nextRow + band, l.h)};
            D3DLOCKED_RECT lock;
            if (FAILED(system->LockRect(&lock, &r, 0))) return false;
            atlas.Compose(lock.pBits, lock.Pitch, nextRow, r.bottom, numbers, reading);
            if (FAILED(system->UnlockRect())) return false;
            POINT at{0, nextRow};
            if (FAILED(d->UpdateSurface(system, &r, back, &at))) return false;
            nextRow = r.bottom;
            if (nextRow == l.h) { std::swap(front, back); visible = true; }
        }
        RECT dest{l.x, l.y, l.x + l.w, l.y + l.h};
        return !visible || SUCCEEDED(d->StretchRect(front, nullptr, picture, &dest, D3DTEXF_NONE));
    }
} g_cache;

// Keep each vtable's own predecessor, even if another module subsequently hooks our slot.
using ResetFn = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
struct Chain { uintptr_t vt; ResetFn previous; };
Chain g_chains[4];
HRESULT WINAPI Reset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* pp) {
    if (g_cache.device == d) g_cache.Release();
    for (auto& c : g_chains) if (c.vt == *(uintptr_t*)d) return c.previous(d, pp);
    return D3DERR_INVALIDCALL;
}
bool WatchReset(IDirect3DDevice9* d) {
    uintptr_t vt = *(uintptr_t*)d;
    for (auto& c : g_chains) {
        if (c.vt == vt) return true;
        if (c.vt) continue;
        if (!ub::HookSlot(vt, 16 * 4, ub::VT(d, 16 * 4), (void*)Reset, (void**)&c.previous, "counter reset")) return false;
        c.vt = vt;
        return true;
    }
    return false;
}
} // namespace

bool ub::WantsCounter() { return (g_switch.load(std::memory_order_relaxed) & 1) != 0; }
void ub::DrawCounter(IDirect3DDevice9* d, IDirect3DSurface9* s) {
    static unsigned applied;
    unsigned state = g_switch.load(std::memory_order_relaxed);
    if (!(state & 1)) return;
    if (state != applied) {
        applied = state;
        g_last = g_since = 0;
        if (g_detail && g_cache.device) g_cache.Restart();
    }
    if (!g_detail) return Compact(d, s);
    // A loading picture may precede the first tick. Wait to build the detailed
    // atlas until the optional pieces line is known.
    if (!g_detailsReady.load(std::memory_order_acquire)) return;
    if (g_cache.device != d && !WatchReset(d)) return;
    if (!g_cache.Draw(d, s)) {
        ub::Log("counter: panel unavailable for format %d until display change", g_cache.desc.Format);
        g_cache.Release();
        g_cache.device = d;
    }
}

static bool Early();
static void Ready() {
    g_countPieces = (int(*)())ub::Want("DebrisPieces");
    g_countsPieces = g_countPieces != nullptr;
    g_detailsReady.store(true, std::memory_order_release);
    if (*g_recordPath && (g_recorder = panel::Recorder::Open(g_recordPath))) {
        g_previous = ub::Shared().onPresent;
        ub::Shared().onPresent = Record;
    }
    ub::RegisterMenuSetting("Overlay", "FrameRate", [](const char* v) {
        unsigned revision = (g_switch.load(std::memory_order_relaxed) & ~1u) + 2;
        g_switch.store(revision | (*v != '0'), std::memory_order_relaxed);
    });
}
UB_MODULE(counter, "FrameRateCounter", Early, Ready, nullptr, nullptr);
static bool Early() {
    ub::Shared().wantsCounter = ub::WantsCounter;
    ub::Shared().drawCounter = ub::DrawCounter;
    g_switch.store(ub::CfgBool("Overlay", "FrameRate", false), std::memory_order_relaxed);
    char position[16];
    ub::CfgStr("Overlay", "Position", "right", position, sizeof position);
    g_center = !_stricmp(position, "center");
    g_detail = ub::CfgBool("Overlay", "Detail", false);
    ub::CfgStr("Overlay", "Title", "", g_title, sizeof g_title);
    ub::CfgStr("Overlay", "Note", "", g_note, sizeof g_note);
    ub::CfgStr("Harness", "CounterLog", "", g_recordPath, sizeof g_recordPath);
    if (g_detail || *g_recordPath) counter_module.preTick = CountTick;
    return true;
}
