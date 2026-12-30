// Test runs only: how long does the graphics card spend on each drawing pass of a frame?
// UNBOUND_Harness_Gpu=<csv path>, UNBOUND_Harness_GpuFrom=<game s>, UNBOUND_Harness_GpuTo=<game s>.
// Off unless UNBOUND_Harness_Gpu is set (no hooks, no queries, no cost).
//
// Columns (microseconds on the GPU, one line per frame, written once at the end):
//   at, frame, total, prepass, occlusion, base, lights, mod_shadows, shadow_depths,
//   effects_pre, fog, translucency, postprocess, effects_post
//
// - total: whole frame from first to last timestamp (after BeginScene in BeginDrawingViewport
//   to before EndScene in EndDrawingViewport), so it also includes resolves, decals and UI.
// - Passes that run across several depth groups or lights are summed per frame.
// - Nested passes get their own column and are ALSO contained in the outer pass:
//     * shadow_depths (0x106D8E0) is nested inside lights (0x103F540) and mod_shadows (0x103E100).
//     * occlusion (0x103B970, GPU occlusion box tests) is nested inside prepass (0xCE55A0) when
//       prepass runs, or standalone after base when prepass is skipped. (0xCE67A0 is CPU-only
//       actor visibility update and already hooked by LessRenderWork.)
// - effects_pre (ambient shading + contact shadows) and effects_post (edge smoothing) bracket
//   our passes in src/render/effects.cpp and are not included in postprocess (0xCD9DD0).
// - Queries are never waited on (GetData without D3DGETDATA_FLUSH) and are polled on the render
//   thread only. A frame whose results are not ready when its ring slot is reused is dropped.
#include "../core/paths.h"
#include "../core/core.h"
#include "../render/scene_targets.h"
#include <d3d9.h>
#include <atomic>
#include <cstdio>

namespace ub {

bool ObserveHarnessScenes(void (*observer)());
}

namespace {

enum Pass {
    TOTAL, PREPASS, OCCLUSION, BASE, LIGHTS, MOD_SHADOWS, SHADOW_DEPTHS,
    EFFECTS_PRE, FOG, TRANSLUCENCY, POSTPROCESS, EFFECTS_POST, MIRROR, PASS_COUNT
};
const char* const kNames[PASS_COUNT] = {
    "total", "prepass", "occlusion", "base", "lights", "mod_shadows", "shadow_depths",
    "effects_pre", "fog", "translucency", "postprocess", "effects_post", "mirror"
};

constexpr int kRing      = 8;                                   // preallocated frames in flight (>= 6)
constexpr int kMaxStamps = 384;                                 // 0 = frame begin, 1 = frame end, 2..383 = pass spans
constexpr int kMaxSpans  = (kMaxStamps - 2) / 2;
int rowLimit = 65536;

struct Span { uint8_t pass; uint16_t beginIdx, endIdx; };

// Harness.MirrorOnly records the viewport and planar probe without stamping
// each drawing pass. CPU spans stop before Present. Times use QPC seconds.
struct Sample {
    double begin, end;
    float cpu;
    int drawn, width;
    float x, y, z;
};
HANDLE stop;
bool mirrors, inProbe;
struct Slot {
    Sample sample;
    IDirect3DQuery9* disjoint;
    IDirect3DQuery9* freq;
    IDirect3DQuery9* stamps[kMaxStamps];
    Span spans[kMaxSpans];
    int numStamps;
    int numSpans;
    uint32_t frame;
    float gameTime;
    float sceneTime;
    bool hasScene;
    bool overflow;
    bool pending;
};

struct Row { float at; uint32_t frame; float us[PASS_COUNT]; Sample sample; };

ub::paths::Path g_path;
double g_from = 11.0, g_to = 20.0;
std::atomic<float> g_gameTime{ -1.0f };                         // written on game thread in PreTick, read on render thread

// Render-thread state (also touched inside IDirect3DDevice9::Reset while UE3 suspends the render thread).
Slot g_ring[kRing];
int g_head, g_tail;
int g_active = -1;
int g_effectSpan[2] = { -1, -1 };
uint32_t g_frameSeq;

IDirect3DDevice9* g_dev;
IDirect3DDevice9* g_failedDev;
bool g_queriesReady;

Row* g_rows;
int g_n;
bool g_done;
uint32_t g_submitted, g_dropped, g_disjoint, g_overflow, g_abandoned;

using Reset_t = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
Reset_t oDeviceReset;
uintptr_t g_resetVt;

float ReadGameTime() {
    char* w = ub::Global<char*>(0x1FFBCA4);
    char* l = w ? ub::At<char*>(w, 0x50) : nullptr;
    char** a = l ? ub::At<char**>(l, 0x3C) : nullptr;
    return a && a[0] ? ub::At<float>(a[0], 0xC34) : -1.0f;
}

void ReleaseQueries() {
    for (Slot& s : g_ring) {
        if (s.pending) { ++g_dropped; s.pending = false; }
        if (s.disjoint) { s.disjoint->Release(); s.disjoint = nullptr; }
        if (s.freq)     { s.freq->Release();     s.freq     = nullptr; }
        for (int i = 0; i < kMaxStamps; ++i) {
            if (s.stamps[i]) { s.stamps[i]->Release(); s.stamps[i] = nullptr; }
        }
        s.numStamps = s.numSpans = 0;
    }
    g_head = g_tail = 0;
    g_active = -1;
    g_effectSpan[0] = g_effectSpan[1] = -1;
    g_dev = nullptr;
    g_queriesReady = false;
}

HRESULT WINAPI HookDeviceReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    ReleaseQueries();
    g_failedDev = nullptr;
    return oDeviceReset(dev, pp);
}

void EnsureResetHook(IDirect3DDevice9* dev) {
    uintptr_t vt = *(uintptr_t*)dev;
    if (vt == g_resetVt) return;
    if (ub::HookSlot(vt, 16 * 4, 0, (void*)HookDeviceReset, (void**)&oDeviceReset, "gpu_time: IDirect3DDevice9::Reset")) {
        g_resetVt = vt;
    }
}

bool EnsureQueries(IDirect3DDevice9* dev) {
    if (g_dev && g_dev != dev) { ReleaseQueries(); g_failedDev = nullptr; }
    if (g_queriesReady && g_dev == dev) return true;
    if (g_failedDev == dev) return false;

    if (!g_rows) {
        g_rows = (Row*)VirtualAlloc(nullptr, rowLimit * sizeof(Row), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    }

    HRESULT hr = S_OK;
    for (Slot& s : g_ring) {
        if (FAILED(hr = dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &s.disjoint))) break;
        if (FAILED(hr = dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &s.freq))) break;
        for (int i = 0; i < kMaxStamps; ++i) {
            if (FAILED(hr = dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &s.stamps[i]))) break;
        }
        if (FAILED(hr)) break;
    }
    if (FAILED(hr)) {
        ReleaseQueries();
        g_failedDev = dev;
        ub::Log("gpu_time: D3D9 timestamp queries unavailable (%08lX)", (unsigned long)hr);
        return false;
    }
    g_dev = dev;
    g_queriesReady = true;
    return true;
}

bool TryResolve(Slot& s) {
    BOOL disjoint = FALSE;
    HRESULT hr = s.disjoint->GetData(&disjoint, sizeof disjoint, 0);
    if (hr == S_FALSE) return false;
    if (FAILED(hr)) { ++g_dropped; return true; }

    UINT64 freq = 0;
    hr = s.freq->GetData(&freq, sizeof freq, 0);
    if (hr == S_FALSE) return false;
    if (FAILED(hr)) { ++g_dropped; return true; }

    UINT64 ts[kMaxStamps];
    for (int i = 0; i < s.numStamps; ++i) {
        hr = s.stamps[i]->GetData(&ts[i], sizeof(UINT64), 0);
        if (hr == S_FALSE) return false;
        if (FAILED(hr)) { ++g_dropped; return true; }
    }

    if (disjoint || freq == 0) { ++g_disjoint; return true; }

    float at = s.hasScene ? s.sceneTime : s.gameTime;
    if (at < g_from || at >= g_to) return true;
    if (s.overflow) ++g_overflow;

    if (g_rows && g_n < rowLimit) {
        const double toUs = 1e6 / (double)freq;
        Row& r = g_rows[g_n++];
        r.at = at;
        r.frame = s.frame;
        if (mirrors) r.sample = s.sample;
        for (int i = 0; i < PASS_COUNT; ++i) r.us[i] = 0.0f;
        if (ts[1] > ts[0]) r.us[TOTAL] = (float)((double)(ts[1] - ts[0]) * toUs);
        for (int i = 0; i < s.numSpans; ++i) {
            const Span& sp = s.spans[i];
            UINT64 a = ts[sp.beginIdx], b = ts[sp.endIdx];
            if (b > a) r.us[sp.pass] += (float)((double)(b - a) * toUs);
        }
    }
    return true;
}

void Harvest() {
    for (int n = 0; n < kRing; ++n) {
        Slot& s = g_ring[g_tail];
        if (!s.pending) break;
        if (!TryResolve(s)) break;                              // preserve frame order without stalling
        s.pending = false;
        g_tail = (g_tail + 1) % kRing;
    }
}

int PendingCount() {
    int c = 0;
    for (const Slot& s : g_ring) if (s.pending) ++c;
    return c;
}

void WriteCsv() {
    FILE* f = _wfopen(g_path, L"w");
    if (!f) {
        ub::Log("gpu_time: cannot open %s for writing", ub::paths::Utf8(g_path).text);
        return;
    }
    fprintf(f, "at,frame");
    for (int i = 0; i < MIRROR; ++i) fprintf(f, ",%s", kNames[i]);
    if (mirrors) fprintf(f, ",mirror,begin,end,render_us,probe_us,drawn,width,x,y,z");
    fprintf(f, "\n");
    for (int k = 0; k < g_n; ++k) {
        const Row& r = g_rows[k];
        fprintf(f, "%.4f,%u", r.at, r.frame);
        for (int i = 0; i < MIRROR; ++i) fprintf(f, ",%.1f", r.us[i]);
        if (mirrors) {
            const auto& m = r.sample;
            fprintf(f, ",%.2f,%.7f,%.7f,%.2f,%.2f,%d,%d,%.3f,%.3f,%.3f", r.us[MIRROR],
                    m.begin, m.end, (m.end - m.begin)*1e6, m.cpu, m.drawn, m.width, m.x, m.y, m.z);
        }
        fprintf(f, "\n");
    }
    fclose(f);
    MEMORYSTATUSEX memory{sizeof memory};
    if (GlobalMemoryStatusEx(&memory))
        ub::Log("gpu_time: free virtual address space at end %u MiB",unsigned(memory.ullAvailVirtual>>20));
    ub::Log("gpu_time: %d frames written to %s (submitted %u, dropped %u, disjoint %u, overflow %u, abandoned %u)",
            g_n, ub::paths::Utf8(g_path).text, g_submitted, g_dropped, g_disjoint, g_overflow, g_abandoned);
}

void MaybeFinish(float gt) {
    if (stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0) gt = float(g_to + 1);
    if (g_done || gt < g_to + 0.05) return;
    if (PendingCount() == 0 || gt >= g_to + 0.5) {
        g_done = true;
        ub::Shared().onEffect = nullptr;
        ReleaseQueries();
        WriteCsv();
    }
}

// Writes collected frames if the game exits cleanly before GpuTo is reached.
struct FlushAtExit {
    ~FlushAtExit() {
        if (g_path[0] && !g_done && g_n > 0) { g_done = true; WriteCsv(); }
    }
} g_flushAtExit;

struct PassScope {
    int spanIdx = -1;
    explicit PassScope(Pass pass, void* renderer = nullptr) {
        if (g_active < 0) return;
        Slot& s = g_ring[g_active];
        // Capture the scene's own world time for lit 3D views (bit 0x1000 = SHOW_Lighting) so frame time matches the tick that drew it.
        if (renderer && !s.hasScene && (ub::At<uint32_t>(renderer, 0x18) & 0x1000u)) {
            s.sceneTime = ub::At<float>(renderer, 0x20);
            s.hasScene = true;
        }
        if (s.numStamps + 2 > kMaxStamps || s.numSpans >= kMaxSpans) {
            s.overflow = true;
            return;
        }
        uint16_t b = (uint16_t)s.numStamps++;
        uint16_t e = (uint16_t)s.numStamps++;
        spanIdx = s.numSpans++;
        s.spans[spanIdx] = { (uint8_t)pass, b, e };
        s.stamps[b]->Issue(D3DISSUE_END);
    }
    ~PassScope() {
        if (spanIdx < 0 || g_active < 0) return;
        Slot& s = g_ring[g_active];
        if (spanIdx < s.numSpans) s.stamps[s.spans[spanIdx].endIdx]->Issue(D3DISSUE_END);
    }
};

void OnEffect(int kind, bool end) {
    if ((unsigned)kind >= 2u || g_active < 0) return;
    Slot& s = g_ring[g_active];
    if (!end) {
        if (s.numStamps + 2 > kMaxStamps || s.numSpans >= kMaxSpans) {
            s.overflow = true;
            g_effectSpan[kind] = -1;
            return;
        }
        uint16_t b = (uint16_t)s.numStamps++;
        uint16_t e = (uint16_t)s.numStamps++;
        int idx = s.numSpans++;
        s.spans[idx] = { (uint8_t)(kind == 0 ? EFFECTS_PRE : EFFECTS_POST), b, e };
        g_effectSpan[kind] = idx;
        s.stamps[b]->Issue(D3DISSUE_END);
    } else {
        int idx = g_effectSpan[kind];
        g_effectSpan[kind] = -1;
        if (idx >= 0 && idx < s.numSpans) s.stamps[s.spans[idx].endIdx]->Issue(D3DISSUE_END);
    }
}

// ---- Frame boundaries: FD3D9DynamicRHI::BeginDrawingViewport (0x18B9B30) and EndDrawingViewport (vtable 0x1DBEC20 + 0x9C -> 0x18B9C80)
using BeginViewport_t = void(__fastcall*)(void*, void*, void*);
using EndViewport_t   = void(__fastcall*)(void*, void*, void*, int, int, int);
BeginViewport_t oBeginViewport;
EndViewport_t   oEndViewport;

void __fastcall HookBeginViewport(void* self, void* edx, void* viewport) {
    oBeginViewport(self, edx, viewport);
    ++g_frameSeq;
    if (g_done) return;

    IDirect3DDevice9* dev = ub::Global<IDirect3DDevice9*>(0x2079CCC);
    if (!dev) return;
    EnsureResetHook(dev);
    if (!EnsureQueries(dev)) return;

    Harvest();

    float gt = g_gameTime.load(std::memory_order_relaxed);
    if (gt < g_from || gt >= g_to + 0.05) {
        MaybeFinish(gt);
        return;
    }

    if (g_active >= 0) {
        g_ring[g_active].disjoint->Issue(D3DISSUE_END);
        g_ring[g_active].pending = false;
        g_active = -1;
        ++g_abandoned;
    }

    Slot& s = g_ring[g_head];
    if (s.pending) {
        // Ring is full and Harvest() just confirmed the oldest slot is still in flight: drop it rather than wait.
        ++g_dropped;
        s.pending = false;
        g_tail = (g_tail + 1) % kRing;
    }

    s.numStamps = 2;
    s.numSpans  = 0;
    s.frame     = g_frameSeq;
    s.gameTime  = gt;
    s.sceneTime = gt;
    s.hasScene  = false;
    s.overflow  = false;
    s.pending   = false;
    g_effectSpan[0] = g_effectSpan[1] = -1;

    s.disjoint->Issue(D3DISSUE_BEGIN);
    if (mirrors) { s.sample = {}; s.sample.begin = ub::Now(); }
    s.stamps[0]->Issue(D3DISSUE_END);
    g_active = g_head;
}

void __fastcall HookEndViewport(void* self, void* edx, void* viewport, int present, int vsync, int unk) {
    if (g_active >= 0) {
        Slot& s = g_ring[g_active];
        if (mirrors) s.sample.end = ub::Now();
        s.stamps[1]->Issue(D3DISSUE_END);
        s.freq->Issue(D3DISSUE_END);
        s.disjoint->Issue(D3DISSUE_END);
        s.pending = true;
        g_head = (g_head + 1) % kRing;
        g_active = -1;
        g_effectSpan[0] = g_effectSpan[1] = -1;
        ++g_submitted;
    }
    oEndViewport(self, edx, viewport, present, vsync, unk);
    if (!g_done && g_queriesReady) {
        Harvest();
        MaybeFinish(g_gameTime.load(std::memory_order_relaxed));
    }
}

// ---- Pass hooks (all verified __thiscall in MirrorsEdge.exe 1.0.1.0 disassembly)
using ProbeFn = void(__thiscall*)(void*, void*);
ProbeFn originalProbe;
void __fastcall Probe(void* self, void*, void* renderer) {
    if (g_active < 0) return originalProbe(self, renderer);
    auto& m = g_ring[g_active].sample;
    auto view = ub::At<void*>(renderer, 0x44);
    if (view) {
        m.x = ub::At<float>(view, 0x1D0);
        m.y = ub::At<float>(view, 0x1D4);
        m.z = ub::At<float>(view, 0x1D8);
    }
    PassScope scope(MIRROR, renderer);
    double begin = ub::Now();
    inProbe = true;
    originalProbe(self, renderer);
    inProbe = false;
    m.cpu += float((ub::Now() - begin) * 1e6);
    if (auto owner = ub::At<void*>(self, 0x10)) m.width = ub::At<int>(owner, 0xBC);
}
void CountMirrorDraw() {
    if (inProbe && g_active >= 0) ++g_ring[g_active].sample.drawn;
}
using Pass1_t = uint32_t(__fastcall*)(void*, void*, uint32_t);
using Pass2_t = uint32_t(__fastcall*)(void*, void*, uint32_t, uint32_t);
using Shadow_t = uint32_t(__fastcall*)(void*, void*, void*, uint32_t);
using Occl_t  = void(__fastcall*)(void*, void*, void*);

Pass2_t  oPrePass, oBasePass, oLights, oPostProcess;
Pass1_t  oModShadows, oFog, oTranslucency;
Shadow_t oShadowDepths;
Occl_t   oOcclusion;

uint32_t __fastcall HookPrePass(void* self, void* edx, uint32_t dpg, uint32_t prePass) {
    PassScope s(PREPASS, self);
    return oPrePass(self, edx, dpg, prePass);
}
uint32_t __fastcall HookBasePass(void* self, void* edx, uint32_t dpg, uint32_t opaque) {
    PassScope s(BASE, self);
    return oBasePass(self, edx, dpg, opaque);
}
uint32_t __fastcall HookLights(void* self, void* edx, uint32_t dpg, uint32_t dirty) {
    PassScope s(LIGHTS, self);
    return oLights(self, edx, dpg, dirty);
}
uint32_t __fastcall HookModShadows(void* self, void* edx, uint32_t dpg) {
    PassScope s(MOD_SHADOWS, self);
    return oModShadows(self, edx, dpg);
}
uint32_t __fastcall HookShadowDepths(void* self, void* edx, void* light, uint32_t dpg) {
    PassScope s(SHADOW_DEPTHS, self);
    return oShadowDepths(self, edx, light, dpg);
}
uint32_t __fastcall HookFog(void* self, void* edx, uint32_t dpg) {
    PassScope s(FOG, self);
    return oFog(self, edx, dpg);
}
uint32_t __fastcall HookTranslucency(void* self, void* edx, uint32_t dpg) {
    PassScope s(TRANSLUCENCY, self);
    return oTranslucency(self, edx, dpg);
}
uint32_t __fastcall HookPostProcess(void* self, void* edx, uint32_t dpg, uint32_t preTrans) {
    PassScope s(POSTPROCESS, self);
    return oPostProcess(self, edx, dpg, preTrans);
}
void __fastcall HookOcclusion(void* self, void* edx, void* view) {
    PassScope s(OCCLUSION, self);
    oOcclusion(self, edx, view);
}

void PreTick(float) {
    if (!g_path[0] || g_done) return;
    g_gameTime.store(ReadGameTime(), std::memory_order_relaxed);
}

bool Early() {
    ub::paths::Diagnostic(g_path, "Gpu");
    if (!g_path[0]) return true;
    g_from = ub::CfgFloat("Harness", "GpuFrom", 11);
    g_to   = ub::CfgFloat("Harness", "GpuTo", 20);

    // EndDrawingViewport is hooked through FD3D9DynamicRHI's vtable so slow.cpp can HookFn 0x18B9C80 at the same time.
    if (!ub::HookFn(0x018B9B30, (void*)HookBeginViewport, (void**)&oBeginViewport, "\x6A\xFF\x68\x48\x3F\xA3\x01", 7, "gpu_time: BeginDrawingViewport") ||
        !ub::HookSlot(0x01DBEC20, 0x9C, 0x018B9C80, (void*)HookEndViewport, (void**)&oEndViewport, "gpu_time: EndDrawingViewport")) {
        g_path[0] = 0;
        return false;
    }

    mirrors = ub::CfgBool("Harness", "MirrorOnly", false);
    if (mirrors) {
        rowLimit = 262144; // multiple ten-second windows without reopening the level
        char name[64]; sprintf_s(name, "unbound_gpu_stop_%lu", GetCurrentProcessId());
        stop = CreateEventA(nullptr, FALSE, FALSE, name);
        return ub::HookFn(0xF9BC80, (void*)Probe, (void**)&originalProbe, "\x55\x8B\xEC\x83\xE4\xF0", 6, "mirror probe time") &&
               ub::ObserveHarnessScenes(CountMirrorDraw);
    }
    int hooks = 0;
    hooks += ub::HookFn(0x00CE55A0, (void*)HookPrePass,      (void**)&oPrePass,      "\x6A\xFF\x68\x80\xBB\x98\x01", 7, "gpu_time: RenderPrePass");
    hooks += ub::HookFn(0x00CE58F0, (void*)HookBasePass,     (void**)&oBasePass,     "\x6A\xFF\x68\xC1\xBB\x98\x01", 7, "gpu_time: RenderBasePass");
    hooks += ub::HookFn(0x0103F540, (void*)HookLights,       (void**)&oLights,       "\x83\xEC\x44\x53\x56\x57\x8B\xF9", 8, "gpu_time: RenderLights");
    hooks += ub::HookFn(0x0103E100, (void*)HookModShadows,   (void**)&oModShadows,   "\x83\xEC\x20\xA1\x30\xA3\xFF\x01", 8, "gpu_time: RenderModulatedShadows");
    hooks += ub::HookFn(0x0106D8E0, (void*)HookShadowDepths, (void**)&oShadowDepths, "\x6A\xFF\x68\xB0\xF0\x9B\x01", 7, "gpu_time: RenderShadowDepths");
    hooks += ub::HookFn(0x0104F350, (void*)HookFog,          (void**)&oFog,          "\x6A\xFF\x68\x78\xC2\x9B\x01", 7, "gpu_time: RenderFog");
    hooks += ub::HookFn(0x0107A750, (void*)HookTranslucency, (void**)&oTranslucency, "\x6A\xFF\x68\xC0\x01\x9C\x01", 7, "gpu_time: RenderTranslucency");
    hooks += supersampling::InstallPost((void*)HookPostProcess, (void**)&oPostProcess);
    hooks += ub::HookFn(0x0103B970, (void*)HookOcclusion,    (void**)&oOcclusion,    "\x55\x8B\xEC\x83\xE4\xF0", 6, "gpu_time: BeginOcclusionTests");

    ub::Shared().onEffect = OnEffect;
    ub::Log("gpu_time: active (%d/9 pass hooks), %.2f..%.2f s -> %s", hooks, g_from, g_to, ub::paths::Utf8(g_path).text);
    return true;
}

} // namespace

UB_MODULE(gpu_time, "HarnessGpu", Early, nullptr, PreTick, nullptr);
