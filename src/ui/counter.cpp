// Cache each readout until it changes. Only the detailed counter needs a second upload surface.
#include "../core/core.h"
#include "../input/shortcuts.h"
#include "../render/present.h"
#include "counter_panel.h"
#include "counter_run.h"
#include "overlay_draw.h"
#pragma comment(lib, "gdi32.lib")


namespace {
std::atomic<unsigned> g_switch; // low bit = on, higher bits change on menu apply/cancel
bool g_center, g_detail, g_countsPieces;
int (*g_countPieces)();
std::atomic<bool> g_detailsReady{};
char g_title[256], g_note[256], g_recordPath[3 * ub::paths::capacity];
float g_ms[4096], g_sorted[4096]; unsigned g_n; double g_last, g_since; int g_frames, g_fps, g_low;
bool g_compactReady;

bool WatchReset(IDirect3DDevice9* d);
struct CompactCache {
    IDirect3DDevice9* device{};
    IDirect3DSurface9 *system{}, *surface{};
    panel::game::Layer layer;
    panel::game::Font large, lowFont;
    int width{}, height{}, fps{}, low{};
    std::unique_ptr<BYTE[]> mask;

    void Release() {
        if (surface) surface->Release();
        if (system) system->Release();
        layer.Release();
        system = surface = nullptr;
        device = nullptr;
    }
    bool Create(IDirect3DDevice9* d, int w, int h, int cap) {
        Release();
        device = d; width = w; height = h; fps = low = -1;
        mask.reset(new(std::nothrow) BYTE[w*h*2]);
        const auto& book = panel::game::Typeface();
        const char* digits = "0123456789";
        return mask && WatchReset(d) &&
            large.Make(MulDiv(cap,100,61),book,panel::game::Regular,digits) &&
            lowFont.Make(MulDiv(cap*6/10,100,61),book,panel::game::Bold,digits) &&
            SUCCEEDED(d->CreateOffscreenPlainSurface(w,h,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&system,nullptr)) &&
            layer.Create(d,w,h,&surface);
    }
    void Compose(unsigned* dst, int pitch, int cap, int rate, int one) const {
        auto alpha = mask.get(), blur = alpha+width*height;
        memset(alpha,0,width*height);
        int pad = cap/2;
        auto line = [&](const panel::game::Font& font, int value, int y, int h) {
            char text[8];
            sprintf_s(text,"%d",std::clamp(value,0,9999));
            int left = width-pad/2-font.Width(text);
            font.Print(std::max(left,1),y-(font.height-h)/2,text,[&](int x,int j,BYTE a) {
                if (unsigned(x) < unsigned(width) && unsigned(j) < unsigned(height)) alpha[j*width+x] = a;
            });
        };
        line(large,rate,pad-pad/2,cap);
        line(lowFont,one,pad+cap,cap*6/10);
        // Soft navy surround plus the trial timer's lower-right shadow. Only
        // recompute when the reading changes, including on very bright roofs.
        int radius = std::max(1,cap/14);
        auto soften = [&](int x, int n, const BYTE* a, int step) {
            int sum = 0;
            for (int k = std::max(-x,-radius); k <= std::min(n-x-1,radius); ++k) sum += a[k*step];
            return sum/(2*radius+1);
        };
        for (int j = 0; j < height; ++j) for (int x = 0; x < width; ++x) {
            int i = j*width+x;
            blur[i] = BYTE(soften(x,width,alpha+i,1));
        }
        for (int j = 0; j < height; ++j) for (int x = 0; x < width; ++x) {
            int i = j*width+x;
            int shadow = soften(j,height,blur+i,width)*3;
            if (x >= radius && j >= radius)
                shadow += soften(j-radius,height,blur+i-radius*(width+1),width);
            unsigned bg = (unsigned(std::min(230,shadow))<<24) | panel::game::Shadow;
            dst[j*pitch+x] = panel::game::Blend(bg,0xFFFFFFFF,alpha[i]);
        }
    }
    bool Draw(IDirect3DDevice9* d, IDirect3DSurface9* s, RECT box, int h) {
        int w = box.right-box.left, rows = box.bottom-box.top;
        if ((device != d || width != w || height != rows) && !Create(d,w,rows,h)) return false;
        if (!surface) return false;
        if (fps != g_fps || low != g_low) {
            D3DLOCKED_RECT lock{};
            if (FAILED(system->LockRect(&lock,nullptr,0))) return false;
            Compose((unsigned*)lock.pBits,lock.Pitch/4,h,g_fps,g_low);
            if (FAILED(system->UnlockRect()) || FAILED(d->UpdateSurface(system,nullptr,surface,nullptr))) return false;
            fps = g_fps; low = g_low;
        }
        return layer.Draw(d,s,box);
    }
} g_compact;

bool SampleCompact(double now) {
    if (g_last > 0 && now > g_last) g_ms[g_n++ % 4096] = (float)((now - g_last) * 1000);
    g_last = now; ++g_frames;
    if (now - g_since > .25) {
        if (g_since > 0) { g_fps = (int)(g_frames / (now - g_since) + .5); g_compactReady = true; }
        g_frames = 0; g_since = now;
        unsigned n = 0; float sum = 0; for (; n < std::min(g_n, 4096u) && sum < 2000; ++n) sum += g_sorted[n] = g_ms[(g_n - 1 - n) % 4096];
        if (n > 20) { unsigned worst = std::max(1u, n / 100); std::nth_element(g_sorted, g_sorted + worst, g_sorted + n, std::greater<float>()); float t = 0; for (unsigned i = 0; i < worst; ++i) t += g_sorted[i]; g_low = t > 0 ? (int)(1000 * worst / t + .5) : 0; }
    }
    return g_compactReady;
}

void Compact(IDirect3DDevice9* d, IDirect3DSurface9* s) {
    if (!SampleCompact(ub::Now())) return;
    D3DSURFACE_DESC q; if (FAILED(s->GetDesc(&q))) return;
    int h = std::max(14, (int)q.Height / 40), pad = h / 2, right = (int)q.Width - pad, w = 4 * (h * 5 / 9 + h / 6);
    if (g_center) right = ((int)q.Width + w) / 2;
    RECT box{ right - w - pad / 2, pad / 2, right + pad / 2, pad + h + h * 7 / 10 + pad };
    if (!g_compact.Draw(d,s,box,h)) {
        static bool warned;
        if (!warned) ub::Log("counter: compact panel unavailable for format %d",q.Format);
        warned = true;
    }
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
    if (!after && !ub::inPhoto) g_recorder->Put({ub::Now(), g_game.load(), g_steps.n.load(), g_pieces.load()});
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
        if (!atlas.MakeGame(q.Width,q.Height,g_center,g_title,Vulkan(d),g_countsPieces,g_note,panel::game::Typeface(),q.Format)) return false;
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
        if (!system) {
            if (atlas.bytes && atlas.l.w < panel::MinWidth) Compact(d, picture);
            return true; // unavailable until Reset or a different picture
        }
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
            if (nextRow == l.h) {
                std::swap(front, back);
                visible = true;
            }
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
    if (g_compact.device == d) g_compact.Release();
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
void RestartClock() {
    g_last = g_since = 0;
    g_n = 0;
    g_frames = g_fps = g_low = 0;
    g_compactReady = false;
    if (g_detail && g_cache.device) g_cache.Restart();
}
} // namespace

bool ub::WantsCounter() { return (g_switch.load(std::memory_order_relaxed) & 1) != 0; }
void ub::DrawCounter(IDirect3DDevice9* d, IDirect3DSurface9* s) {
    static unsigned applied;
    unsigned state = g_switch.load(std::memory_order_relaxed);
    if (!(state & 1)) return;
    if (state != applied) {
        applied = state;
        RestartClock();
    }
    // A loading picture may precede the first tick and font handoff.
    if (!g_detailsReady.load(std::memory_order_acquire)) return;
    if (!g_detail) return Compact(d,s);
    if (g_cache.device != d && !WatchReset(d)) return;
    if (!g_cache.Draw(d, s)) {
        const bool tiny = g_cache.atlas.bytes && g_cache.atlas.l.w < panel::MinWidth;
        if (tiny) {
            ub::Log("counter: detailed panel too small for %ux%u, using compact until display change",
                    g_cache.desc.Width, g_cache.desc.Height);
        } else {
            ub::Log("counter: panel unavailable for %ux%u format %d until display change",
                    g_cache.desc.Width, g_cache.desc.Height, g_cache.desc.Format);
        }
        g_cache.Release();
        g_cache.device = d;
        if (tiny) Compact(d, s);
    }
}

static bool Early();
static void Ready() {
    if (ub::WantsCounter()) panel::game::Enable();
    g_countPieces = (int(*)())ub::Want("DebrisPieces");
    g_countsPieces = g_countPieces != nullptr;
    g_detailsReady.store(true, std::memory_order_release);
    if (*g_recordPath && (g_recorder = panel::Recorder::Open(g_recordPath))) {
        g_previous = ub::Shared().onPresent;
        ub::Shared().onPresent = Record;
    }
    ub::RegisterMenuSetting("Overlay", "FrameRate", [](const char* v) {
        if (*v != '0') panel::game::Enable();
        unsigned revision = (g_switch.load(std::memory_order_relaxed) & ~1u) + 2;
        g_switch.store(revision | (*v != '0'), std::memory_order_relaxed);
    });
}
UB_MODULE(counter, "FrameRateCounter", Early, Ready, nullptr, nullptr);
static bool Early() {
    ub::Shared().wantsCounter = ub::WantsCounter;
    ub::Shared().drawCounter = ub::DrawCounter;
    ub::resumeCounter = RestartClock; // A pause is not one exceptionally long frame.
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
