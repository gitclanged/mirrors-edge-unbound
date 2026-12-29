// Test runs only: where do the slowest frames spend their time?
// UNBOUND_Harness_Slow=<file prefix>, UNBOUND_Harness_SlowFrom=<game s>, UNBOUND_Harness_SlowTo=<game s>. Writes <prefix>_game.csv and
// <prefix>_render.csv once at the end, one line per frame, microseconds inside each function (inner ones are included in outer ones).
// Signalling the event Local\unbound_slow_stop_<process id> ends the recording early.
// The frame clocks are also shared under the name Local\unbound_slow_<process id>, so that a program outside can look at a slow frame while it lasts.
#include "../core/paths.h"
#include "../core/core.h"
#include <cstdio>
#include <intrin.h>
#include <tuple>
#include <utility>

namespace {
enum Id { ENGINE, WORLD, FENCE, WRITEBACK, PARTICLES, SOUND, LIGHTENV, DECAL, NEWPARTICLES, CLIENT, TEXSCAN, LEVELS, STEPSTART, STEPWAIT, PARTSYNC, SUBMIT, CLEANUP, GAMECOLS,
          SCENE = GAMECOLS, VISIBLE, END, OCCLUSION, GPUEVENT, SHADERS, TEXCOPY, DRAWS, QUERIES, BUFFERS, TEXTURES, COPIES, TARGETS,
          BEFORE_SCENE, BUFFER_TIME, BUFFER_BYTES, COLS };
const char* const names[COLS] = { "engine", "world", "wait_render", "physics_writeback", "particles", "sound", "light_env", "decals", "new_particles", "windows",
    "texture_scan", "level_streaming", "physics_start", "physics_wait", "particle_sync", "physics_submit", "physics_cleanup", "scene", "visibility", "end_frame", "wait_occlusion", "wait_gpu_event", "new_shaders", "texture_copy",
    "n_draws", "n_queries", "new_buffers", "new_textures", "n_copies", "n_targets", "pre_scene_us", "new_buffer_us", "new_buffer_bytes" };
constexpr int kRows = 72000; // one complete flyby
struct Row { float at, us, cpu, col[COLS]; int core, moved; float mhz; };
struct Shared { volatile LONG64 drawBegin, endBegin, tickBegin, fenceBegin, fenceEnd; volatile LONG frame; DWORD game, render; volatile float at; } g_none, *g_shared = &g_none;
inline LONG64 Ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
Row *g_rows[2]; int g_n[2]; float g_now[COLS]; double g_from, g_to; ub::paths::Path g_path; bool g_done; double g_perUs; HANDLE g_stop;
inline double Us() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart * g_perUs; }
struct Timer { int id; double t = Us(); Timer(int i) : id(i) { if (id == FENCE) g_shared->fenceBegin = Ticks(); } ~Timer() { g_now[id] += (float)(Us() - t); if (id == FENCE) g_shared->fenceEnd = Ticks(); } };

// Harness.Commands=1 with Slow. Only the render command consumer runs
// this dispatch site. One entry per type, including repeated small jobs.
namespace commands {
struct Cost { unsigned table, calls; float total, peak; };
struct Sample {
    unsigned count, overflow; float work, idle, tail; ULONG64 cycles; Cost top[5];
    double begin, end, fence; float gap; unsigned next;
};
struct Meter {
    Cost types[128];
    unsigned n;
    Sample row;
    void Add(unsigned table, float us) {
        row.work += us; ++row.count;
        for (unsigned i=0; i<n; ++i) if (types[i].table==table) {
            auto& c=types[i]; c.total+=us; ++c.calls;
            if (us>c.peak) c.peak=us;
            return;
        }
        if (n<128) types[n++]={table,1,us,us}; else ++row.overflow;
    }
    void Rank() {
        for (unsigned i=0; i<n; ++i) {
            auto c=types[i];
            for (auto& slot: row.top) if (c.total>slot.total) std::swap(c,slot);
        }
    }
} meter;
Sample* rows;
bool active;
double start, last;
unsigned table;
ULONG64 cycles;
struct Fence {
    double enter, leave, last, maxAt;
    float yield, peak, peek, other;
    int count, left, pump;
} wait, *waits;
std::atomic<void*> frameFence;
void __cdecl SleepInFence(float seconds) {
    double a=Us();
    ((void(__cdecl*)(float))0x10ED040)(seconds);
    double b=Us();
    wait.last=b;
    ++wait.count;
    wait.yield+=(float)(b-a);
    if (b-a>wait.peak) { wait.peak=(float)(b-a); wait.maxAt=a; }
}
void __cdecl Peek() {
    double a=Us();
    if (a-wait.last>wait.other) wait.other=(float)(a-wait.last);
    ((void(__cdecl*)())0x10ED5F0)();
    double b=Us();
    if (b-a>wait.peek) wait.peek=(float)(b-a);
}
void Begin() {
    meter.n=0; meter.row={};
    QueryThreadCycleTime(GetCurrentThread(),&cycles);
    meter.row.begin=last=start=Us();
    active=true;
}
void Finish(double now) {
    if (!active) return;
    active=false;
    ULONG64 cpu=0; QueryThreadCycleTime(GetCurrentThread(),&cpu);
    meter.row.cycles=cpu-cycles;
    // The engine sums QPC ticks waiting for the ring. EndDrawingCommand
    // clears the counter after EndDrawingViewport returns (0xB7262F).
    meter.row.idle=(float)(ub::Global<unsigned>(0x1FFA638)*g_perUs);
    meter.row.end=now;
    if (table) meter.Add(table,(float)(now-start)); // scene command up to its first draw
    meter.Rank();
}
int __fastcall Execute(void* cmd) {
    const unsigned vt=ub::At<unsigned>(cmd,0);
    const bool measuring=active;
    if (measuring) {
        table=vt; start=Us();
        if (start-last>meter.row.gap) { meter.row.gap=(float)(start-last); meter.row.next=vt; }
    }
    int size=((int(__thiscall*)(void*))ub::VT(cmd,4))(cmd);
    if (active) {
        last=Us();
        if (vt==0x1C18348 && ub::At<void*>(cmd,4)==frameFence.load(std::memory_order_relaxed))
            meter.row.fence=last;
        if (measuring && table) meter.Add(vt,(float)(last-start));
        else meter.row.tail=(float)(last-start);
    }
    table=0;
    return size;
}
__declspec(naked) void Dispatch() {
    __asm mov ecx,esi
    __asm jmp Execute
}
bool Install() {
    rows=(Sample*)VirtualAlloc(nullptr,kRows*sizeof(Sample),MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    waits=(Fence*)VirtualAlloc(nullptr,kRows*sizeof(Fence),MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!rows || !waits) return false;
    if (!ub::PatchCall(0xB30D18,0x10ED040,(void*)SleepInFence,"game wait yield") ||
        !ub::PatchCall(0xB30D0D,0x10ED5F0,(void*)Peek,"game wait messages")) return false;
    unsigned char call[9]={0xE8,0,0,0,0,0x90,0x90,0x90,0x90};
    const uintptr_t offset=(uintptr_t)Dispatch-0xB3079D;
    memcpy(call+1,&offset,4);
    return ub::PatchBytes(0xB30798,call,"\x8B\x16\x8B\x42\x04\x8B\xCE\xFF\xD0",9,"render command times");
}
void Write() {
    ub::paths::Path p; _snwprintf_s(p, _TRUNCATE, L"%ls_commands.csv",g_path);
    FILE* f=_wfopen(p, L"w"); if (!f) return;
    fprintf(f,"at,n,overflow,work,idle,tail,cycles,begin,end,fence,gap,next");
    for (int j=1;j<=5;++j) fprintf(f,",vt%d,n%d,total%d,peak%d",j,j,j,j);
    fprintf(f,"\n");
    for (int i=0;i<g_n[1];++i) {
        const Sample& r=rows[i];
        fprintf(f,"%.4f,%u,%u,%.1f,%.1f,%.1f,%llu",g_rows[1][i].at,r.count,r.overflow,r.work,r.idle,r.tail,r.cycles);
        fprintf(f,",%.1f,%.1f,%.1f,%.1f,%u",r.begin,r.end,r.fence,r.gap,r.next);
        for (auto& x:r.top) fprintf(f,",%u,%u,%.1f,%.1f",x.table,x.calls,x.total,x.peak);
        fprintf(f,"\n");
    }
    fclose(f);
    _snwprintf_s(p, _TRUNCATE, L"%ls_fences.csv",g_path);
    f=_wfopen(p, L"w"); if (!f) return;
    fprintf(f,"at,enter,leave,max_at,yield,peak,peek,other,count,left,pump\n");
    for (int i=0;i<g_n[0];++i) {
        const auto& w=waits[i];
        fprintf(f,"%.4f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%d,%d,%d\n",
                g_rows[0][i].at,w.enter,w.leave,w.maxAt,w.yield,w.peak,w.peek,w.other,w.count,w.left,w.pump);
    }
    fclose(f);
}
}

template <int ID, uintptr_t AT, class R, class... A> struct Fn {
    using F = R(__fastcall*)(void*, void*, A...); static inline F o;
    static R __fastcall Run(void* self, void* edx, A... a) {
        Timer t{ ID };
        if constexpr (ID == FENCE) {
            if (commands::waits) {
                auto& w=commands::wait;
                w={}; w.enter=w.last=t.t;
                std::tie(w.left,w.pump)=std::tie(a...);
                if (w.left==1 && !w.pump) commands::frameFence.store(self,std::memory_order_relaxed);
                o(self,edx,a...);
                w.leave=Us();
                return;
            }
        }
        // Time from the previous EndDrawingViewport return to the first scene, including idle time.
        if constexpr (ID == SCENE) {
            if (commands::rows) commands::Finish(t.t);
            if (g_shared->drawBegin && !g_now[SCENE] && !g_now[BEFORE_SCENE])
                g_now[BEFORE_SCENE] = (float)(t.t - g_shared->drawBegin * g_perUs);
        }
        return o(self, edx, a...);
    }
    static void Hook(const char* expect, size_t n) { if (!ub::HookFn(AT, (void*)Run, (void**)&o, expect, n, names[ID])) ub::Log("slow: no %s", names[ID]); }
    // For functions that the mod itself replaces: once it has done so, go in front of its version. Before, the mod would find our jump and give up.
    static void Late(const char* expect, size_t n) {
        if (ub::Global<uint8_t>(AT) != 0xE9) return Hook(expect, n);
        o = (F)(AT + 5 + ub::Global<int>(AT + 1)); const int to = (int)((uintptr_t)Run - (AT + 5)); DWORD was; VirtualProtect((void*)(AT + 1), 4, PAGE_EXECUTE_READWRITE, &was); ub::Global<int>(AT + 1) = to; VirtualProtect((void*)(AT + 1), 4, was, &was);
    }
};
using Submit_t = void(__cdecl*)(void*, float, float, int); Submit_t oSubmit;
void __cdecl Submit(void* s, float a, float b, int c) { Timer t{ SUBMIT }; oSubmit(s, a, b, c); }
// Inside physics_start, between fetching the previous step and submitting
// this one. Only time the world's call. Other callers can be outside a tick.
void __cdecl Cleanup() { Timer t{ CLEANUP }; ((void(__cdecl*)())0xABF650)(); }
// How fast this core runs right now: 3 cycles per step, whatever the clock of the time stamp counter says.
float Mhz() {
    unsigned x = 3; const unsigned __int64 a = __rdtsc(); for (int i = 0; i < 1500; ++i) x = x * 0x01000193u + 1; const unsigned __int64 b = __rdtsc();
    static volatile unsigned keep; keep = x; static double tsc; static unsigned __int64 t0 = a; static double u0 = Us(); if (Us() - u0 > 1e6) tsc = (double)(b - t0) / (Us() - u0);
    return tsc > 0 ? (float)(1500 * 4 * tsc / (double)(b - a)) : 0;
}
float GameTime() {
    char* w = ub::Global<char*>(0x1FFBCA4); char* l = w ? ub::At<char*>(w, 0x50) : nullptr; char** a = l ? ub::At<char**>(l, 0x3C) : nullptr;
    return a && a[0] ? ub::At<float>(a[0], 0xC34) : -1;
}
void Frame(int side, int first, int last) {
    static double before[2], cpuBefore[2]; static int core[2]; static float at; double t = Us(); if (!side) at = GameTime();
    ULONG64 c; QueryThreadCycleTime(GetCurrentThread(), &c); double cpu = (double)c;
    if (at >= g_from && at < g_to && g_n[side] < kRows && before[side]) {
        Row& r = g_rows[side][g_n[side]++]; r.at = at; r.us = (float)(t - before[side]); r.cpu = (float)(cpu - cpuBefore[side]); r.core = (int)GetCurrentProcessorNumber(); r.moved = r.core != core[side]; core[side] = r.core; r.mhz = Mhz();
        for (int i = first; i < last; ++i) r.col[i] = g_now[i];
        if (side && commands::rows) commands::rows[g_n[1]-1]=commands::meter.row;
        if (!side && commands::waits) commands::waits[g_n[0]-1]=commands::wait;
    }
    for (int i = first; i < last; ++i) g_now[i] = 0;
    before[side] = t; cpuBefore[side] = cpu;
}
void Write(int side, int first, int last, const char* name) {
    ub::paths::Path p; _snwprintf_s(p, _TRUNCATE, L"%ls_%hs.csv", g_path, name); FILE* f = _wfopen(p, L"w"); if (!f) return;
    fprintf(f, "at,us,cycles,core,moved,mhz"); for (int i = first; i < last; ++i) fprintf(f, ",%s", names[i]); fprintf(f, "\n");
    for (int k = 0; k < g_n[side]; ++k) { Row& r = g_rows[side][k]; fprintf(f, "%.4f,%.1f,%.0f,%d,%d,%.0f", r.at, r.us, r.cpu, r.core, r.moved, r.mhz); for (int i = first; i < last; ++i) fprintf(f, ",%.1f", r.col[i]); fprintf(f, "\n"); }
    fclose(f);
}
using Query_t = int(__fastcall*)(void*, void*, void*, void*, int, int); Query_t oQuery;
int __fastcall Query(void* self, void* edx, void* q, void* out, int size, int wait) {
    Timer t{ (uintptr_t)_ReturnAddress() == 0x18B4AC7 ? GPUEVENT : OCCLUSION }; return oQuery(self, edx, q, out, size, wait);
}
// Count calls of the render thread to the graphics device. Also measure the
// creation cost of vertex and index buffers and the total requested length.
template <int ID, int SLOT, class... A> struct Call {
    using F = HRESULT(WINAPI*)(void*, A...); static inline F o;
    static HRESULT WINAPI Run(void* d, A... a) {
        if (GetCurrentThreadId() == g_shared->render) {
            g_now[ID] += 1;
            if constexpr (ID == BUFFERS) {
                g_now[BUFFER_BYTES] += (float)std::get<0>(std::tie(a...));
                Timer t{ BUFFER_TIME };
                return o(d, a...);
            }
        }
        return o(d, a...);
    }
    static void Hook(void* d) { ub::HookSlot(*(uintptr_t*)d, SLOT * 4, 0, (void*)Run, (void**)&o, names[ID]); }
};
using P = void*; using U = UINT;
void CountCalls() {
    void* d = ub::Global<void*>(0x2079CCC); static bool done; if (done || !d) return; done = true;
    Call<DRAWS, 81, U, U, U>::Hook(d); Call<DRAWS, 82, U, INT, U, U, U, U>::Hook(d); Call<DRAWS, 83, U, U, P, U>::Hook(d); Call<DRAWS, 84, U, U, U, U, P, U, P, U>::Hook(d); Call<QUERIES, 118, U, P>::Hook(d);
    Call<BUFFERS, 26, U, DWORD, DWORD, U, P, P>::Hook(d); Call<BUFFERS, 27, U, DWORD, U, U, P, P>::Hook(d); Call<TEXTURES, 23, U, U, U, DWORD, U, U, P, P>::Hook(d); Call<COPIES, 31, P, P>::Hook(d); Call<COPIES, 34, P, P, P, P, U>::Hook(d);
    Call<TARGETS, 37, DWORD, P>::Hook(d);
}
using End_t = void(__fastcall*)(void*, void*, int, int, int, int); End_t oEnd;
void __fastcall End(void* self, void* edx, int a, int b, int c, int d) {
    CountCalls(); g_shared->render = GetCurrentThreadId(); g_shared->endBegin = Ticks(); { Timer t{ END }; oEnd(self, edx, a, b, c, d); } g_shared->drawBegin = Ticks(); ++g_shared->frame; Frame(1, GAMECOLS, COLS);
    if (commands::rows) { commands::table=0; commands::Begin(); }
}

void PreTick(float) {
    if (!g_path[0] || g_done) return;
    g_now[STEPSTART] = ub::Shared().physicsStart; g_now[STEPWAIT] = ub::Shared().physicsWait; ub::Shared().physicsStart = ub::Shared().physicsWait = 0;
    Frame(0, 0, GAMECOLS); g_shared->game = GetCurrentThreadId(); g_shared->tickBegin = Ticks(); g_shared->at = GameTime();
    if ((GameTime() >= g_to || WaitForSingleObject(g_stop, 0) == WAIT_OBJECT_0) && g_n[0] > 100) {
        g_done = true; Write(0, 0, GAMECOLS, "game"); Write(1, GAMECOLS, COLS, "render");
        if (commands::rows) commands::Write();
        ub::Log("slow: %d game frames and %d render frames written", g_n[0], g_n[1]);
    }
}
bool Early() {
    ub::paths::Diagnostic(g_path, "Slow");
    if (!g_path[0]) return true;
    LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_perUs = 1e6 / f.QuadPart;
    g_from = ub::CfgFloat("Harness", "SlowFrom", 11); g_to = ub::CfgFloat("Harness", "SlowTo", 20);
    char name[64]; sprintf_s(name, "Local\\unbound_slow_%lu", GetCurrentProcessId());
    if (HANDLE m = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), name)) if (void* v = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, sizeof(Shared))) g_shared = (Shared*)v;
    for (auto& r : g_rows) {
        r = (Row*)VirtualAlloc(nullptr, kRows * sizeof(Row), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!r) { g_path[0]=0; return false; }
    }
    if (ub::CfgBool("Harness","Commands",false) && !commands::Install()) { g_path[0]=0; return false; }
    Fn<ENGINE, 0xECD580, void, float>::Hook("\x6A\xFF\x68\x6A\x4A\x9A\x01", 7);
    Fn<WORLD, 0xB5B830, void, int, float>::Hook("\x83\xEC\x48\x53\x55\x56", 6);
    Fn<FENCE, 0xB30CA0, void, int, int>::Hook("\x83\xEC\x10\x53\x56\x8D\x44\x24\x10", 9);
    Fn<WRITEBACK, 0xABEA60, void, void*>::Hook("\x6A\xFF\x68\xDB\x7E\x96\x01", 7);
    Fn<SOUND, 0x10D6F30, void, int>::Hook("\x83\xEC\x30\x8B\x44\x24\x34", 7);
    Fn<LIGHTENV, 0xFF4B60, void>::Hook("\x55\x8B\xEC\x83\xE4\xF8", 6);
    Fn<DECAL, 0xFC73F0, void>::Hook("\x6A\xFF\x68\x08\x25\x9B\x01", 7);
    Fn<NEWPARTICLES, 0xD5D360, void>::Hook("\x83\x3D\xA8\x62\xF6\x01\x00", 7);
    Fn<CLIENT, 0x419380, void, float>::Hook("\x56\x57\x8B\xF9\xE8\xC7\x81\x00\x00", 9);
    Fn<LEVELS, 0xB8BB10, void, void*>::Hook("\x6A\xFF\x68\x00\x2F\x97\x01", 7);
    Fn<PARTICLES, 0xD5CB90, void, float>::Hook("\x55\x8B\xEC\x83\xE4\xF0", 6);
    Fn<PARTSYNC, 0xF8F260, void, float>::Hook("\xA1\xD0\x86\x01\x02\x56", 6);
    ub::HookFn(0xAC1700, (void*)Submit, (void**)&oSubmit, "\x83\xEC\x10\x53\x56\x57", 6, "physics submit");
    ub::PatchCall(0xAC2DE1, 0xABF650, (void*)Cleanup, "physics cleanup");
    Fn<SCENE, 0xCE6C80, void>::Hook("\x6A\xFF\x68\x31\xBD\x98\x01", 7);
    Fn<VISIBLE, 0xCE32F0, void>::Hook("\x55\x8B\xEC\x83\xE4\xF0", 6);
    Fn<SHADERS, 0x18B6D40, void*, void*, void*>::Hook("\x6A\xFF\x68\x61\x3A\xA3\x01", 7);
    Fn<SHADERS, 0x18B6E00, void*, void*, void*>::Hook("\x6A\xFF\x68\xA1\x3A\xA3\x01", 7);
    ub::HookFn(0x18B49B0, (void*)Query, (void**)&oQuery, "\x55\x8B\xEC\x83\xE4\xF8", 6, "gpu query");
    ub::HookFn(0x18B9C80, (void*)End, (void**)&oEnd, "\x8B\x44\x24\x04\x83\xEC\x10", 7, "end of the render frame");
    char stop[64]; sprintf_s(stop, "Local\\unbound_slow_stop_%lu", GetCurrentProcessId()); g_stop = CreateEventA(nullptr, TRUE, FALSE, stop);
    return true;
}
void Ready() {
    if (!g_path[0]) return;
    Fn<TEXSCAN, 0xB2E670, void, float>::Late("\x83\xEC\x3C\x56\x57\x8B\xF9", 7);
    Fn<TEXCOPY, 0xC050C0, void>::Late("\x6A\xFF\x68\x50\xCD\x97\x01", 7);
    Fn<TEXCOPY, 0xC05400, void>::Late("\x83\xEC\x08\x53\x55\x56", 6);
}
} // namespace
UB_MODULE(slow, "HarnessSlow", Early, Ready, PreTick, nullptr);
