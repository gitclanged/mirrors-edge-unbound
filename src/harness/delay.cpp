// Test runs only: how old is a mouse movement when the picture that contains it is finished?
// UNBOUND_Harness_Delay=<csv file>, DelayFrom and DelayTo in game seconds. A thread sends single mouse counts to Windows, 4 to 11 ms apart. Each one is
// followed through raw input, the game tick that uses it, the picture drawn from that tick, and the moment the graphics card has finished it.
// Not in it: the mouse itself, Windows handing the picture to the screen, and the screen. Vulkan only: the native renderer does not allow the last step.
#include "../core/paths.h"
#include "../core/core.h"
#include "../render/present.h"
#include "events.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <intrin.h>
#include <vector>

namespace {
struct Trip { double sent, taken, world, scene, present, back, done; float clock; };
constexpr int kTrips = 4096, kQueries = 16;
ub::paths::Path g_path; double g_from, g_to;
Trip g_trips[kTrips]; volatile LONG g_n;                                              // written by the game thread up to `world`, then by the render thread, then by Watch
volatile LONG64 g_sent;                                                               // when the count that is on its way was sent, 0 = none
double g_taken, g_takenSent; float g_clock; bool g_run, g_done;
struct Pending { IDirect3DQuery9* q; volatile LONG trip; } g_q[kQueries]; int g_qAt; int g_drawing = -1;

char* Info() { char* w = ub::Global<char*>(0x1FFBCA4); char* l = w ? ub::At<char*>(w, 0x50) : nullptr; char** a = l ? ub::At<char**>(l, 0x3C) : nullptr; return a ? a[0] : nullptr; }
LONG64 Bits(double d) { LONG64 b; memcpy(&b, &d, 8); return b; }
double FromBits(LONG64 b) { double d; memcpy(&d, &b, 8); return d; }

bool keys;
double sampleAt;
void Record(double at, float stamp) {
    if (g_takenSent && g_n < kTrips) {
        g_trips[g_n] = {g_takenSent,g_taken,at,0,0,0,0,stamp};
        InterlockedIncrement(&g_n);
    }
    sampleAt = g_takenSent = 0;
}
void Picture(float stamp, bool turned) {
    if (sampleAt) Record(sampleAt, stamp);
    else if (!keys && turned && g_takenSent) Record(ub::Now(), stamp);
}
// Deliver alternating strafe presses and releases through the harness's
// regular game input path. Never synthesize keyboard events on the desktop.
void Key(float) {
    if (g_takenSent) return;
    auto engine = ub::Global<void*>(0x1FF8B20);
    auto client = engine ? ub::At<char*>(engine,0x2C8) : nullptr;
    auto view = client ? ub::At<void*>(client,0x44) : nullptr;
    if (!view) return;
    static int code[2], sequence;
    if (!code[0] || !code[1]) {
        char** names = ub::Global<char**>(0x204E7D8);
        for (int i = 0; i < ub::Global<int>(0x204E7DC); ++i) if (names[i]) {
            auto name = (const wchar_t*)(names[i]+0x10);
            if (!_wcsicmp(name,L"A")) code[0] = i;
            if (!_wcsicmp(name,L"D")) code[1] = i;
        }
        if (!code[0] || !code[1]) return;
    }
    LONG64 sent = InterlockedExchange64(&g_sent,0);
    if (!sent && (g_run || !(sequence&1))) return;
    if (sent) { g_takenSent=FromBits(sent); g_taken=ub::Now(); }
    ub::SendKey(client+0x3C,view,code[sequence/2],!(sequence&1));
    sequence=(sequence+1)%4;
}
DWORD WINAPI Send(void*) {
    unsigned seed = 1; LONG step = 1;
    while (!g_done) {
        seed = seed * 1103515245 + 12345; double until = ub::Now() + .004 + (seed >> 16 & 0x7FFF) / 32767.0 * .007;
        if (keys) until+=.03;
        Sleep(keys ? 33 : 3); while (ub::Now() < until) _mm_pause();
        if (!g_run || InterlockedCompareExchange64(&g_sent, 0, 0)) continue;           // the last one is still on its way
        if (keys) { InterlockedExchange64(&g_sent,Bits(ub::Now())); continue; }
        INPUT in{}; in.type = INPUT_MOUSE; in.mi.dx = step; in.mi.dwFlags = MOUSEEVENTF_MOVE; step = -step;
        InterlockedExchange64(&g_sent, Bits(ub::Now())); SendInput(1, &in, sizeof in);
    }
    return 0;
}
void Taken(LONG x) {                                                                  // game thread, right after the counts were fetched
    if (!x) return;
    if (LONG64 s = InterlockedExchange64(&g_sent, 0)) { g_takenSent = FromBits(s); g_taken = ub::Now(); }
}
using World_t = void(__fastcall*)(void*, void*, int, float); World_t oWorld;
void __fastcall World(void* w, void* edx, int type, float dt) {
    double at = ub::Now(); oWorld(w, edx, type, dt);
    char* i = Info(); if (!i) return;
    g_clock = ub::At<float>(i, 0xC38); float t = ub::At<float>(i, 0xC34); g_run = t >= g_from && t < g_to;
    if (ub::Shared().inStep) {
        if (g_takenSent && !sampleAt) sampleAt=at;
    } else Record(at,g_clock);
}
using Scene_t = void(__fastcall*)(void*, void*); Scene_t oScene;
void (*onScene)();
void __fastcall Scene(void* self, void* edx) {                                        // render thread. The picture knows the clock of the tick it was made from.
    if (onScene) onScene();
    if (int n = g_n; n && g_drawing < 0) for (int k = n - 1; k >= 0 && k > n - 6; --k) {
        if (g_trips[k].scene) break;
        // Record() receives WorldInfo.RealTimeSeconds. Scene +20 is world
        // time, which can diverge on a flight or a pause. Match real time
        // directly rather than searching the renderer for any equal float.
        if (ub::At<float>(self,0x28) == g_trips[k].clock) { g_trips[k].scene = ub::Now(); g_drawing = k; break; }
    }
    oScene(self, edx);
}
} // namespace

// Both measurements need the same scene entry point. Install it once in
// either module order. GPU timing alone never starts the input threads.
namespace ub {
bool ObserveHarnessScenes(void (*observer)()) {
    static bool installed;
    if (!installed)
        installed = HookFn(0xCE6C80, (void*)Scene, (void**)&oScene, "\x6A\xFF\x68\x31\xBD\x98\x01", 7, "harness: scene");
    if (installed && observer) onScene = observer;
    return installed;
}
} // namespace ub

namespace {
void Presenting(IDirect3DDevice9* d, bool after) {
    if (g_drawing < 0) return;
    Trip& t = g_trips[g_drawing];
    if (after) { t.back = ub::Now(); g_drawing = -1; return; }
    t.present = ub::Now(); Pending& p = g_q[g_qAt++ % kQueries];
    if (p.trip >= 0 || (!p.q && FAILED(d->CreateQuery(D3DQUERYTYPE_EVENT, &p.q)))) return;
    p.q->Issue(D3DISSUE_END); InterlockedExchange(&p.trip, g_drawing);
}
DWORD WINAPI Watch(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    while (!g_done) {
        bool any = false;
        for (Pending& p : g_q) if (LONG k = p.trip; k >= 0) {
            any = true; if (!g_trips[k].back) continue;                               // the render thread is still inside Present
            if (HRESULT r = p.q->GetData(nullptr, 0, 0); r != S_FALSE) { if (r == S_OK) g_trips[k].done = ub::Now(); InterlockedExchange(&p.trip, -1); }
        }
        if (any) for (int i = 0; i < 40; ++i) _mm_pause(); else Sleep(0);
    }
    return 0;
}
void Write() {
    const LONG count = g_n;
    std::vector<double> all, wait, rest;
    try { all.reserve(count); wait.reserve(count); rest.reserve(count); }
    catch (const std::exception&) { static ub::MemoryWarning low; low("delay report"); return; }
    FILE* f = _wfopen(g_path, L"w"); if (!f) return;
    // Optional absolute QPC seconds to correlate a trip with a cleanup or other
    // engine event. The original seven columns remain relative milliseconds.
    bool clock = ub::CfgBool("Harness", "DelayQpc", false);
    fprintf(f, "sent,taken,world,scene,present,back,done%s\n", clock ? ",qpc" : "");
    for (int i = 0; i < count; ++i) {
        const Trip& t = g_trips[i]; if (!t.done || !t.scene) continue;
        auto ms = [&](double v) { return (v - t.sent) * 1000; };
        fprintf(f, "0,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f", ms(t.taken), ms(t.world), ms(t.scene), ms(t.present), ms(t.back), ms(t.done));
        if (clock) fprintf(f, ",%.9f", t.sent);
        fputc('\n', f);
        all.push_back(ms(t.done)); wait.push_back(ms(t.taken)); rest.push_back(ms(t.done) - ms(t.taken));
    }
    fclose(f); if (all.empty()) { ub::Log("delay: nothing measured, %ld sent on", g_n); return; }
    auto mean = [](std::vector<double>& v) { double s = 0; for (double x : v) s += x; return s / v.size(); }; double a = mean(all), w = mean(wait), r = mean(rest);
    std::sort(all.begin(), all.end());
    ub::Log("delay: %u of %ld movements, sent to picture finished %.2f ms on average, median %.2f, 95 %% below %.2f, 99 %% below %.2f | waiting for the game %.2f, tick to finished picture %.2f",
            (unsigned)all.size(), g_n, a, all[all.size() / 2], all[all.size() * 95 / 100], all[all.size() * 99 / 100], w, r);
}
void Post(float) {
    char* i; if (!g_path[0] || g_done || !(i = Info()) || ub::At<float>(i, 0xC34) < g_to + .3f || g_n < 50) return;
    g_done = true; Write();
}
bool Early();
UB_MODULE(delay, "HarnessDelay", Early, nullptr, nullptr, Post);
bool Early() {
    ub::paths::Diagnostic(g_path, "Delay");
    if (!g_path[0]) return true;
    g_from = ub::CfgFloat("Harness", "DelayFrom", 11); g_to = ub::CfgFloat("Harness", "DelayTo", 20); for (Pending& p : g_q) p.trip = -1;
    if (!ub::HookFn(0xB5B830, (void*)World, (void**)&oWorld, "\x83\xEC\x48\x53\x55\x56", 6, "delay: world tick") || !ub::ObserveHarnessScenes(nullptr)) return false;
    ub::Log("delay: the picture's clock is at +28");
    keys = ub::CfgBool("Harness","DelayKey",false);
    if (!keys) ub::Shared().mouseTaken = Taken;
    else { delay_module.preTick = Key; ub::Log("delay: synthetic strafe keys"); }
    ub::Shared().onWorldPicture = Picture;
    ub::Shared().onPresent = Presenting;
    CreateThread(nullptr, 0, Send, nullptr, 0, nullptr); CreateThread(nullptr, 0, Watch, nullptr, 0, nullptr);
    return true;
}
} // namespace
