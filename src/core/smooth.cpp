// Fewer long frames. Every part has its own switch in [Smooth], see docs/dev/SLOW_FRAMES.md for the measurements behind them.
//
// 1. Threads. In the slowest frames the game thread does about the same work as always, but for 1 to 3 ms it is not running. Likely causes are
//    other threads on its core, PhysX workers above all: Windows lifts a thread that wakes up above one that is busy. The few threads a frame
//    waits for can rank above the rest, and PhysX workers then lose that lift. Off until frame rate and input delay were measured with it.
// 2. Texture detail. The game may start 3 MB of new texture detail in every frame, however short. Now it is 3 MB per 1/62 s. As in the original,
//    the texture that crosses the limit still starts, so with large textures it is one per frame instead of several.
// 3. Clean-up of deleted objects looks at the clock after every object instead of every 100.
// 4. The search for unused objects stops the game for a moment once a minute. If the picture stands still before that, it happens then.
// 5. Shaders are created while a level loads instead of when they are first seen (off: costs memory and loading time).
#include "../core/core.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
// ---- 1. threads
int g_first, g_workers, g_workerCores;                       // settings: priority of the frame's threads, of PhysX workers, cores for PhysX workers
DWORD g_gameThread;
constexpr int kMinCores = 6;                                 // the frame's threads spin while they wait: with few cores they would starve the others

enum Role { OTHER, FRAME, PHYSX };
struct Range { uintptr_t from, to; bool has(uintptr_t a) const { return a >= from && a < to; } };
Range ModuleRange(const char* name) {
    char* b = (char*)GetModuleHandleA(name);
    return b ? Range{ (uintptr_t)b, (uintptr_t)b + ((IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew))->OptionalHeader.SizeOfImage } : Range{};
}
// DXVK names its threads. Its shader compilers already run at low priority and stay there.
bool RendererName(const wchar_t* n) {
    for (const wchar_t* w : { L"dxvk-cs", L"dxvk-submit", L"dxvk-queue", L"dxvk-frame", L"dxvk-descriptor" }) if (n && !wcscmp(n, w)) return true;
    return false;
}
DWORD_PTR LastCores(DWORD_PTR mask, int n) {                 // the n highest cores of the mask, or all of them
    DWORD_PTR r = 0;
    for (int bit = sizeof mask * 8 - 1; bit >= 0 && n > 0; --bit) if (mask >> bit & 1) { r |= (DWORD_PTR)1 << bit; --n; }
    return n > 0 ? mask : r;
}
int CountCores(DWORD_PTR m) { int n = 0; for (; m; m &= m - 1) ++n; return n; }

// Windows does most of the work for devices (graphics card, USB, network) on one core, usually the first. It interrupts whatever runs there: on the
// test PC 31 % of core 0 and 42,000 times a second, and Windows preferred exactly that core for the game's main thread. A frame caught by it takes
// up to twice as long. So the frame's threads stay on the other cores. The graphics card sends far more interrupts in a level than in the menu, and on
// this PC they keep a second core busy (13 %), so the cores are measured again five seconds after a level starts.
int g_avoid; DWORD_PTR g_interrupted = 1;                    // setting; cores found so far, the first one is assumed
struct CoreTime { LONGLONG idle, kernel, user, dpc, irq; ULONG interrupts; };   // SystemProcessorPerformanceInformation
struct Core { DWORD id; int number, physical; };             // one entry of Windows' list of CPU sets
constexpr double kInterrupted = .05;                         // share of its time
DWORD_PTR Interrupted(const CoreTime* a, const CoreTime* b, int n, double limit = kInterrupted) {
    DWORD_PTR r = 0;
    for (int i = 0; i < n; ++i) {
        const double all = double(b[i].kernel - a[i].kernel + b[i].user - a[i].user), device = double(b[i].dpc - a[i].dpc + b[i].irq - a[i].irq);   // kernel contains the other three
        if (all > 0 && device > limit * all) r |= (DWORD_PTR)1 << i;
    }
    return r;
}
// The cores left for the frame's threads: without the interrupted ones and their second halves (SMT), but never fewer than kMinCores - 1.
DWORD_PTR FrameCores(DWORD_PTR mine, DWORD_PTR interrupted, const std::vector<Core>& cores) {
    DWORD_PTR twins = interrupted;
    for (const Core& a : cores) for (const Core& b : cores) if (a.physical == b.physical && interrupted >> a.number & 1) twins |= (DWORD_PTR)1 << b.number;
    for (DWORD_PTR away : { twins, interrupted, (DWORD_PTR)1 }) if (CountCores(mine & ~away) >= kMinCores - 1) return mine & ~away;
    return mine;
}
// The busiest ones only, if leaving all of them would leave too few.
DWORD_PTR WorstCores(const CoreTime* a, const CoreTime* b, int n, DWORD_PTR mine) {
    for (double limit = kInterrupted; limit < .5; limit *= 1.5) if (DWORD_PTR r = Interrupted(a, b, n, limit) | 1; CountCores(mine & ~r) >= kMinCores - 1) return r;
    return 1;
}
// Only a thread at one of our two values is touched, so a priority chosen by the game, Windows or another tool stays.
bool MayChange(int now, int wanted, int ours) { return now != wanted && (now == THREAD_PRIORITY_NORMAL || now == ours); }

DWORD RenderThread() {                                       // GRenderingThread, a FRunnableThreadWin with its thread id at +18h
    __try { char* t = ub::Global<char*>(0x1FFA640); return t ? ub::At<DWORD>(t, 0x18) : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }       // it is replaced when the video settings change
}
bool InFront() { DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid); return pid == GetCurrentProcessId(); }

using Next_t = LONG(NTAPI*)(HANDLE, HANDLE, ACCESS_MASK, ULONG, ULONG, HANDLE*);
using Info_t = LONG(NTAPI*)(HANDLE, int, void*, ULONG, ULONG*);
using Name_t = HRESULT(WINAPI*)(HANDLE, PWSTR*);
using Sys_t = LONG(NTAPI*)(int, void*, ULONG, ULONG*);
using Sets_t = BOOL(WINAPI*)(HANDLE, const ULONG*, ULONG);
using SetInfo_t = BOOL(WINAPI*)(SYSTEM_CPU_SET_INFORMATION*, ULONG, ULONG*, HANDLE, ULONG);
Next_t g_next; Info_t g_info; Name_t g_name; Sys_t g_system; Sets_t g_setSets;
std::vector<Core> g_cores;

void ListCores(SetInfo_t get) try {
    ULONG n = 0; if (get) get(nullptr, 0, &n, GetCurrentProcess(), 0);
    std::vector<char> b(n); if (!n || !get((SYSTEM_CPU_SET_INFORMATION*)b.data(), n, &n, GetCurrentProcess(), 0)) return;
    for (ULONG at = 0; at < n; at += ((SYSTEM_CPU_SET_INFORMATION*)&b[at])->Size) {
        const auto& s = ((SYSTEM_CPU_SET_INFORMATION*)&b[at])->CpuSet;
        if (s.Group == 0 && s.LogicalProcessorIndex < sizeof(DWORD_PTR) * 8) g_cores.push_back({ s.Id, s.LogicalProcessorIndex, s.CoreIndex });
    }
} catch (const std::exception&) { g_cores.clear(); ub::Log("CPU list unavailable, not enough memory"); }
int CoreTimes(CoreTime* t) { ULONG n = 0; return g_system && g_system(8, t, sizeof(CoreTime) * 32, &n) >= 0 ? (int)(n / sizeof(CoreTime)) : 0; }
// A wish, not a ban: when all the other cores are busy, Windows may still use the interrupted one.
void Place(HANDLE thread, DWORD_PTR where, DWORD_PTR mine) {
    if (g_avoid == 2) { SetThreadAffinityMask(thread, where); return; }
    ULONG ids[32], n = 0;
    if (where != mine) for (const Core& c : g_cores) if (where >> c.number & 1) ids[n++] = c.id;
    g_setSets(thread, n ? ids : nullptr, n);
}

void Arrange(bool front) {
    static int saidFrame = -1, saidPhysx = -1; static DWORD_PTR saidCores, saidWhere;
    DWORD_PTR cores = 0, system; GetProcessAffinityMask(GetCurrentProcess(), &cores, &system);
    const DWORD_PTR where = g_avoid && g_setSets ? FrameCores(cores, g_interrupted, g_cores) : cores;
    int first = CountCores(cores) >= kMinCores && front ? g_first : THREAD_PRIORITY_NORMAL, frame = 0, physx = 0;
    DWORD render = RenderThread(); Range core = ModuleRange("PhysXCore.dll"), loader = ModuleRange("PhysXLoader.dll");
    HANDLE last = nullptr, h = nullptr;
    while (g_next(GetCurrentProcess(), last, THREAD_QUERY_INFORMATION | THREAD_SET_INFORMATION, 0, 0, &h) >= 0) {
        if (last) CloseHandle(last);
        last = h;
        DWORD id = GetThreadId(h); uintptr_t start = 0; g_info(h, 9, &start, sizeof start, nullptr);      // ThreadQuerySetWin32StartAddress
        Role role = id == g_gameThread || (render && id == render) ? FRAME : core.has(start) || loader.has(start) ? PHYSX : OTHER;
        PWSTR name = nullptr;
        if (role == OTHER && g_name && g_name(h, &name) >= 0) { if (RendererName(name)) role = FRAME; LocalFree(name); }
        int now = GetThreadPriority(h);
        if (role == FRAME) {
            ++frame; if (MayChange(now, first, g_first)) SetThreadPriority(h, first);
            if (g_avoid && g_setSets) Place(h, where, cores);
        }
        if (role == PHYSX) {
            ++physx;
            if (MayChange(now, g_workers, g_workers)) SetThreadPriority(h, g_workers);
            if (g_first > 0) SetThreadPriorityBoost(h, first > 0);                                       // TRUE = no lift on waking up
            if (g_workerCores > 0) SetThreadAffinityMask(h, LastCores(cores, g_workerCores));
        }
    }
    if (last) CloseHandle(last);
    if (frame == saidFrame && physx == saidPhysx && cores == saidCores && where == saidWhere) return;
    saidFrame = frame; saidPhysx = physx; saidCores = cores; saidWhere = where;
    if (g_avoid) ub::Log("smooth: requested cores %zX of %zX for the frame, avoiding %zX", (size_t)where, (size_t)cores, (size_t)g_interrupted);
    ub::Log("smooth: %d threads of the frame at priority %+d, %d PhysX threads at %+d on %d of %d cores, process class %lX", frame, first, physx, g_workers,
        g_workerCores > 0 ? std::min(g_workerCores, CountCores(cores)) : CountCores(cores), CountCores(cores), GetPriorityClass(GetCurrentProcess()));
}
// Threads come and go (video settings, PhysX scenes), and the game leaves and comes back to the front. Windows reports both, so this thread sleeps
// until something happened, then waits a moment, because a new thread gets its name only after it started. At most one round per second.
bool g_inFront;
void CALLBACK FrontChanged(HWINEVENTHOOK, DWORD, HWND w, LONG, LONG, DWORD, DWORD at) {
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid); const bool front = pid == GetCurrentProcessId();
    if (front != g_inFront) (front ? ub::Shared().frontCame : ub::Shared().frontLeft) = at;                             // for the log line of a stuck pace
    g_inFront = front; SetEvent(ub::Shared().threadStarted);
}
std::atomic<bool> g_level{ false };                          // a level has been running for a moment: measure now
bool WaitForChange() {
    for (;;) {
        const DWORD wake = MsgWaitForMultipleObjects(1, &ub::Shared().threadStarted, FALSE, INFINITE, QS_ALLINPUT);
        if (wake == WAIT_OBJECT_0) return true;
        if (wake == WAIT_FAILED) { ub::Log("smooth: thread watcher stopped, error %lu", GetLastError()); return false; }
        MSG m; while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
    }
}
DWORD WINAPI Watch(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    g_inFront = InFront(); SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, FrontChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
    static CoreTime before[32], after[32];
    for (;;) {
        const bool level = g_level.exchange(false);
        const int n = g_avoid ? CoreTimes(before) : 0; Arrange(InFront()); Sleep(level ? 2000 : 800);
        if (n && CoreTimes(after) == n) {
            DWORD_PTR cores = 1, system; GetProcessAffinityMask(GetCurrentProcess(), &cores, &system);
            const DWORD_PTR found = WorstCores(before, after, n, cores), use = level ? found : g_interrupted | found;      // the level decides, elsewhere only more are added
            if (use != g_interrupted) { g_interrupted = use; Arrange(InFront()); }
        }
        if (!WaitForChange()) return 0;
        Sleep(200);
    }
}

// ---- 2. texture detail started per frame
constexpr uint32_t kTextureBytes = 0x300000;
uint32_t g_textureBytes = kTextureBytes;
// The streamer need not run in every frame (FastTick.TextureStreamingRate runs it 62 times a second), so what counts is the time since its last
// run. At 1/62 s per frame and above every run has the stock amount.
struct Scan {
    float clock = -1; double since = 0;                      // the streamer adds the time to its own clock in every run
    uint32_t Bytes(float now, float dt) {
        if (now != clock) { clock = now; since = 0; }
        if (!(dt > 0 && dt < (float)ub::kStockDt)) { since = 0; return kTextureBytes; }
        since = std::min(since + dt, ub::kStockDt + dt);     // no saving up while nothing runs
        return (uint32_t)(kTextureBytes * (since / ub::kStockDt));
    }
} g_scan;
uint32_t TextureAmount(float dt) {
    char* all = ub::Global<char*>(0x1FFA614); char* one = all && ub::At<int>(all, 8) > 0 ? ub::At<char**>(all, 4)[0] : nullptr;
    if (!one || ub::At<uintptr_t>(one, 0) != 0x1C18128) return kTextureBytes;
    uint32_t n = g_scan.Bytes(ub::At<float>(one, 0x30), dt);
    return ub::At<int>(one, 0x28) ? kTextureBytes : n;       // it hurries after a level change, leave it the full amount then
}

// ---- 3. deleting objects: UObject::IncrementalPurgeGarbage looks at the clock when the object index divides by 100
#ifndef GAME_DELETING                                       // the test puts these two somewhere else
#define GAME_DELETING 0x2027FF0                             // a flag the game sets while an object is being deleted
#define GAME_CLOCK 0x112FBF7                                // where its loop reads the clock
#endif
int g_deleted;
__declspec(naked) void Deleted() {                           // in place of "mov [2027FF0h], edi", right after an object's destructor
    __asm {
        mov dword ptr ds:[GAME_DELETING], edi
        mov g_deleted, 1
        ret
    }
}
__declspec(naked) void DivideBy100() {                       // in place of "mov eax, 51EB851Fh"
    __asm {
        cmp g_deleted, 0
        jne look
        mov eax, 0x51EB851F
        ret
    look:
        mov g_deleted, 0
        mov dword ptr [esp], GAME_CLOCK
        ret
    }
}

// ---- 4. searching for unused objects
struct View { float x, y, z; int pitch, yaw, roll; };
struct Still {                                               // for how long has the picture not moved? Breathing and idle sway do not count.
    View from{}; double since = 0;
    static bool Turned(int a, int b) { return std::abs((int)(int16_t)(a - b)) > 180; }                   // one degree
    double Seconds(const View& v, double now) {
        float dx = v.x - from.x, dy = v.y - from.y, dz = v.z - from.z;
        if (!(dx * dx + dy * dy + dz * dz <= 9) || Turned(v.pitch, from.pitch) || Turned(v.yaw, from.yaw) || Turned(v.roll, from.roll)) { from = v; since = now; }
        return now - since;
    }
} g_still;
bool g_quiet; float g_before = -1; char* g_world;
float& SinceSearch(char* w) { return ub::At<float>(w, 0x184); }                                          // UWorld.TimeSinceLastPendingKillPurge
// The search stops the game for 4 to 6 ms and the original does it once a minute. Early only if it is nearly due and the player rests anyway.
bool SearchNow(float since, float interval, double still) { return interval > 0 && since > interval * .9f && since <= interval && still > 2; }
// The game also asks for a search by itself, by setting the time to the interval + 1 (B51AF0): when a part of the level goes, and level scripts wait for it.
// They load the next part only when the last one has left the memory. That request must run in the very next step, as in the original, whatever the player does.
// It once waited for a rest like the search of every minute, and the door to a part that was not loaded yet showed the sky and the city behind it.
constexpr float kAsked = 1, kOffer = .25f;                    // our own offer is a different number, so the two are never mixed up
bool Asked(float since, float interval) { return interval > 0 && since > interval; }
// Due, but the player is moving: wait for a rest, at most two more intervals and only while there is plenty of memory.
bool SearchLater(float since, float interval, double still, double waited, unsigned long long room) { return interval > 0 && since > interval * .99f && !Asked(since, interval) && still <= 2 && waited < 2 * interval && room > 700ull << 20; }
double g_waited;
unsigned long long Room() {                                  // free addresses, looked up once a second
    static unsigned long long room; static double at = -1; const double now = ub::Now();
    if (at < 0 || now - at > 1) { MEMORYSTATUSEX m; m.dwLength = sizeof m; room = GlobalMemoryStatusEx(&m) ? m.ullAvailVirtual : 0; at = now; }
    return room;
}

char* World() {
    char* w = ub::Global<char*>(0x1FFBCA4);
    if (!w || ub::Global<int>(0x204A378) > 0 || ub::Global<int>(0x204A300) || ub::Global<int>(0x204A308)) return nullptr;     // loading, or still deleting
    return w;
}
bool Look(View& v) {                                         // PlayerController.PlayerCamera.CameraCache.POV
    char* e = ub::Global<char*>(0x1FF8B20);
    if (!e || ub::At<int>(e, 0x2C0) < 1) return false;
    char* lp = **(char***)(e + 0x2BC); char* pc = lp ? ub::At<char*>(lp, 0x40) : nullptr; char* cam = pc ? ub::At<char*>(pc, 0x2D0) : nullptr;
    if (!cam) return false;
    v = ub::At<View>(cam, 0x4D4); return true;
}
void Offer() {
    g_before = -1; View v; char* w = World();
    if (!w || !Look(v)) return;
    float interval = ub::At<float>(ub::Global<char*>(0x1FF8B20), 0x2B4); double still = g_still.Seconds(v, ub::Now());
    if (SearchNow(SinceSearch(w), interval, still)) { g_before = SinceSearch(w); g_world = w; SinceSearch(w) = interval + kOffer; }
    else if (SinceSearch(w) > interval * .99f && SearchLater(SinceSearch(w), interval, still, g_waited, Room())) { g_waited += SinceSearch(w) - interval * .98f; SinceSearch(w) = interval * .98f; }
}
void TakeBack(float dt) {                                    // the game did not search in this frame: forget the offer, or it would do so later in full motion
    if (g_before >= 0 && ub::Global<char*>(0x1FFBCA4) == g_world) {
        const float interval = ub::At<float>(ub::Global<char*>(0x1FF8B20), 0x2B4); float& since = SinceSearch(g_world);
        if (since > g_before && since < interval + kAsked) since = g_before + dt;                           // from interval + 1 on the game itself has asked meanwhile
    }
    g_before = -1;
}
void __fastcall Search(void* world, void*) {
    ub::slow::Scope step(ub::Shared().watch.game, "object search");
    double t = ub::Now(); ((void(__fastcall*)(void*, void*))0xB54D80)(world, nullptr); g_waited = 0;
    if (const double ms = (ub::Now() - t) * 1e3; ms >= .05) ub::Log("smooth: search for unused objects took %.1f ms%s", ms, g_before >= 0 ? ", while the picture stood still" : "");
}
using Remove_t = void(__fastcall*)(void*, void*, void*); Remove_t oRemove;
void __fastcall Remove(void* world, void* edx, void* streaming) {
    ub::slow::Scope step(ub::Shared().watch.game, "level removal");
    double t = ub::Now(); oRemove(world, edx, streaming); t = ub::Now() - t;
    if (t > .001) ub::Log("smooth: taking a part of the level away took %.1f ms", t * 1e3);
}

// ---- 5. shaders. The game reads this instead of its own setting bInitializeShadersOnDemand.
int g_onDemand = 1; bool g_shaders;

void PatchAddress(uint8_t* code, const void* target) { uint32_t a = (uint32_t)(uintptr_t)target; memcpy(code + 2, &a, 4); }

bool Early() {
    g_first = std::clamp(ub::CfgInt("Smooth", "FrameThreadPriority", 2), 0, 2);
    g_avoid = std::clamp(ub::CfgInt("Smooth", "AvoidInterruptedCore", 1), 0, 2);
    g_workers = std::clamp(ub::CfgInt("Smooth", "PhysicsThreadPriority", 0), -2, 1);
    g_workerCores = std::clamp(ub::CfgInt("Smooth", "PhysicsThreadCores", 0), 0, 32);
    if (ub::CfgBool("Smooth", "TextureDetailPerSecond", true)) {
        uint8_t cmp[6] = { 0x3B, 0x0D }; PatchAddress(cmp, &g_textureBytes);                              // cmp ecx, [g_textureBytes]
        ub::PatchBytes(0xB2EA8F, cmp, "\x81\xF9\x00\x00\x30\x00", 6, "texture detail per frame");
    }
    if (ub::CfgBool("Smooth", "ShortCleanUpSteps", true)) {
        uint8_t a[6] = { 0xE8, 0, 0, 0, 0, 0x90 }, b[5] = { 0xE8 };
        uint32_t ra = (uint32_t)Deleted - 0x112FBC1, rb = (uint32_t)DivideBy100 - 0x112FBE2; memcpy(a + 1, &ra, 4); memcpy(b + 1, &rb, 4);
        if (ub::PatchBytes(0x112FBDD, b, "\xB8\x1F\x85\xEB\x51", 5, "clean-up steps")) ub::PatchBytes(0x112FBBC, a, "\x89\x3D\xF0\x7F\x02\x02", 6, "clean-up steps");
    }
    g_quiet = ub::CfgBool("Smooth", "SearchUnusedWhenStill", true);
    if (ub::CfgBool("Smooth", "LogLongWork", true)) {
        ub::PatchCall(0xB5C43B, 0xB54D80, (void*)Search, "search for unused objects");
        ub::HookFn(0xB85110, (void*)Remove, (void**)&oRemove, "\x83\xEC\x1C\x8B\x44\x24\x20", 7, "UWorld::RemoveFromWorld");
    }
    if (ub::CfgBool("Smooth", "ShadersAtLoad", false)) {
        uint8_t cmp[7] = { 0x83, 0x3D }; PatchAddress(cmp, &g_onDemand);                                  // cmp dword ptr [g_onDemand], 0
        g_shaders = ub::PatchBytes(0xB1E6CD, cmp, "\x83\x3D\x40\xA3\xFF\x01\x00", 7, "shaders of a material") & ub::PatchBytes(0xB2986F, cmp, "\x83\x3D\x40\xA3\xFF\x01\x00", 7, "shaders of a file");
    }
    return true;
}
void Ready() {
    if (g_shaders) g_onDemand = 0;                            // not earlier: the game's common shaders are read at its start, and nobody needs all of them
    g_gameThread = GetCurrentThreadId();
    if (g_first == 0 && g_workers == 0 && g_workerCores == 0 && g_avoid == 0) return;
    HMODULE nt = GetModuleHandleA("ntdll.dll"), k = GetModuleHandleA("kernel32.dll");
    g_next = (Next_t)GetProcAddress(nt, "NtGetNextThread"); g_info = (Info_t)GetProcAddress(nt, "NtQueryInformationThread");
    g_name = (Name_t)GetProcAddress(k, "GetThreadDescription"); g_system = (Sys_t)GetProcAddress(nt, "NtQuerySystemInformation");
    g_setSets = (Sets_t)GetProcAddress(k, "SetThreadSelectedCpuSets"); ListCores((SetInfo_t)GetProcAddress(k, "GetSystemCpuSetInformation"));
    HANDLE t = g_next && g_info && ub::Shared().threadStarted ? CreateThread(nullptr, 0, Watch, nullptr, 0, nullptr) : nullptr;
    if (t) CloseHandle(t); else ub::Log("smooth: thread priorities not available on this Windows");
}
void LevelRuns() {
    static float before; char* w = ub::Global<char*>(0x1FFBCA4); char* l = w ? ub::At<char*>(w, 0x50) : nullptr; char** a = l ? ub::At<char**>(l, 0x3C) : nullptr;
    const float now = a && a[0] ? ub::At<float>(a[0], 0xC34) : 0;                                          // WorldInfo.TimeSeconds
    if (now >= 5 && before < 5) { g_level = true; SetEvent(ub::Shared().threadStarted); }
    before = now;
}
void PreTick(float dt) { g_textureBytes = TextureAmount(dt); if (g_quiet) Offer(); if (g_avoid) LevelRuns(); }
void PostTick(float dt) { if (g_quiet) TakeBack(dt); }
} // namespace
UB_MODULE(smooth, "Smooth", Early, Ready, PreTick, PostTick);
