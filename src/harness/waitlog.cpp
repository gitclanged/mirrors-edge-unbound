// Test runs only: in which call to Windows does the renderer's submit thread stand still while it shows a picture?
//   UNBOUND_Harness_WaitLog=<csv>   every wait of that thread over 0.3 ms, and of all other threads over 2 ms if the graphics driver asked for it.
// Columns: start (seconds of the performance counter), ms, thread, submit thread or not, call, time limit in ms (-1 none, -2 unknown), result, the
// callers on the stack that lie in modules, the nearest first. Off unless it is set: no hooks, no cost.
#include "../core/paths.h"
#include "../core/core.h"
#include "../../third_party/minhook/include/MinHook.h"
#include <atomic>
#include <cstdio>
#include <intrin.h>
#include <iterator>
#include <tlhelp32.h>
#include <utility>

namespace {
constexpr int kRows = 1 << 17, kCallers = 8;
struct Row { double at; float ms, limit; DWORD thread; int call; LONG result; uintptr_t callers[kCallers]; };
struct Range { uintptr_t from, to; char name[40]; bool driver; };
ub::paths::Path g_path; Row* g_rows; std::atomic<unsigned> g_n; unsigned g_written; DWORD g_submit; Range g_ranges[256]; std::atomic<int> g_rangeCount; FILE* g_file;
thread_local bool t_inside;

// Graphics kernel calls all take one pointer, so one shape fits all of them.
const char* const kGraphics[] = { "Present", "PresentMultiPlaneOverlay", "PresentMultiPlaneOverlay2", "PresentMultiPlaneOverlay3", "PresentRedirected", "SubmitPresentToHwQueue", "SubmitPresentBltToHwQueue",
    "WaitForSynchronizationObject", "WaitForSynchronizationObject2", "WaitForSynchronizationObjectFromCpu", "WaitForSynchronizationObjectFromGpu", "WaitForVerticalBlankEvent", "WaitForVerticalBlankEvent2", "WaitForIdle",
    "Escape", "SubmitCommand", "SubmitCommandToHwQueue", "SubmitSignalSyncObjectsToHwQueue", "SubmitWaitForSyncObjectsToHwQueue", "SignalSynchronizationObjectFromCpu", "SignalSynchronizationObjectFromGpu", "SignalSynchronizationObjectFromGpu2",
    "GetScanLine", "GetPresentHistory", "GetDeviceState", "QueryAdapterInfo", "QueryStatistics", "Lock2", "MakeResident", "CheckMultiPlaneOverlaySupport3", "CheckOcclusion", "GetMultiPlaneOverlayCaps", "SetDisplayMode",
    "SetSyncRefreshCountWaitTarget", "GetPresentQueueEvent", "AcquireKeyedMutex2", "ReleaseKeyedMutex2", "QueryVideoMemoryInfo", "SetQueuedLimit", "GetSetSwapChainMetadata" };
constexpr int kGraphicsCount = (int)std::size(kGraphics);
enum { WaitOne = 100, WaitMany, Delay, WaitAlert, WaitKeyed, SignalWait };
const char* Name(int call) {
    static const char* const waits[] = { "NtWaitForSingleObject", "NtWaitForMultipleObjects", "NtDelayExecution", "NtWaitForAlertByThreadId", "NtWaitForKeyedEvent", "NtSignalAndWaitForSingleObject" };
    return call >= 100 ? waits[call - 100] : kGraphics[call];
}
float Limit(const LARGE_INTEGER* t) { return !t ? -1.f : t->QuadPart > 0 ? -2.f : float(t->QuadPart / -1e4); }

bool AfterCall(uintptr_t a) {                                   // some parts of a module cannot be read
    __try { const uint8_t* c = (const uint8_t*)a; return c[-5] == 0xE8 || (c[-6] == 0xFF && (c[-5] & 0x38) == 0x10) || (c[-2] == 0xFF && (c[-1] & 0x38) == 0x10) || (c[-3] == 0xFF && (c[-2] & 0x38) == 0x10); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
struct Watch {
    int call; float limit; double from; uintptr_t stack; bool on;
    Watch(int c, float l, void* s) : call(c), limit(l), from(0), stack((uintptr_t)s), on(!t_inside) { if (on) from = ub::Now(); }
    void Done(LONG result) {
        if (!on) return;
        const double now = ub::Now(); const float ms = float((now - from) * 1000); const DWORD me = GetCurrentThreadId();
        if (ms < (me == g_submit ? .3f : 2.f) || !g_rows) return;
        uintptr_t found[kCallers]{}; int n = 0; bool driver = false; const int count = g_rangeCount;
        const uintptr_t top = __readfsdword(4);
        for (uintptr_t p = stack; p + 4 <= top && p < stack + 0x1000 && n < kCallers; p += 4) {
            const uintptr_t a = *(uintptr_t*)p;
            for (int i = 0; i < count; ++i) if (a >= g_ranges[i].from && a < g_ranges[i].to) {
                if (AfterCall(a)) { found[n++] = a; driver |= g_ranges[i].driver; }          // only what follows a call instruction
                break;
            }
        }
        if (me != g_submit && !driver) return;
        Row& r = g_rows[g_n++ % kRows]; r = { from, ms, limit, me, call, result }; memcpy(r.callers, found, sizeof found);
    }
};
template <int I> struct Graphics {
    using F = LONG(WINAPI*)(void*); static inline F o;
    static LONG WINAPI Run(void* p) { Watch w(I, -2, &p); const LONG r = o(p); w.Done(r); return r; }
};
LONG(WINAPI* oOne)(HANDLE, BOOLEAN, LARGE_INTEGER*); LONG WINAPI One(HANDLE h, BOOLEAN a, LARGE_INTEGER* t) { Watch w(WaitOne, Limit(t), &h); const LONG r = oOne(h, a, t); w.Done(r); return r; }
LONG(WINAPI* oMany)(ULONG, HANDLE*, int, BOOLEAN, LARGE_INTEGER*); LONG WINAPI Many(ULONG n, HANDLE* h, int k, BOOLEAN a, LARGE_INTEGER* t) { Watch w(WaitMany, Limit(t), &n); const LONG r = oMany(n, h, k, a, t); w.Done(r); return r; }
LONG(WINAPI* oDelay)(BOOLEAN, LARGE_INTEGER*); LONG WINAPI DelayIt(BOOLEAN a, LARGE_INTEGER* t) { Watch w(Delay, Limit(t), &a); const LONG r = oDelay(a, t); w.Done(r); return r; }
LONG(WINAPI* oAlert)(void*, LARGE_INTEGER*); LONG WINAPI Alert(void* at, LARGE_INTEGER* t) { Watch w(WaitAlert, Limit(t), &at); const LONG r = oAlert(at, t); w.Done(r); return r; }
LONG(WINAPI* oKeyed)(HANDLE, void*, BOOLEAN, LARGE_INTEGER*); LONG WINAPI Keyed(HANDLE h, void* k, BOOLEAN a, LARGE_INTEGER* t) { Watch w(WaitKeyed, Limit(t), &h); const LONG r = oKeyed(h, k, a, t); w.Done(r); return r; }

void Hook(HMODULE m, const char* name, void* to, void** from) {
    void* at = m ? (void*)GetProcAddress(m, name) : nullptr;
    if (at && MH_CreateHook(at, to, from) == MH_OK && MH_QueueEnableHook(at) == MH_OK) return;
    if (m && !at) ub::Log("waitlog: no %s here", name);
}
template <int... I> void HookGraphics(HMODULE win32u, std::integer_sequence<int, I...>) {
    char n[96]; ((sprintf_s(n, "NtGdiDdDDI%s", kGraphics[I]), Hook(win32u, n, (void*)Graphics<I>::Run, (void**)&Graphics<I>::o)), ...);
}
void Modules() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0); MODULEENTRY32 m{ sizeof m }; int n = 0;
    for (BOOL ok = Module32First(s, &m); ok && n < 256; ok = Module32Next(s, &m)) {
        Range& r = g_ranges[n++]; r.from = (uintptr_t)m.modBaseAddr; r.to = r.from + m.modBaseSize; strncpy_s(r.name, m.szModule, _TRUNCATE);
        r.driver = !_strnicmp(r.name, "amd", 3) || !_strnicmp(r.name, "ati", 3) || !_stricmp(r.name, "dxgi.dll") || !_strnicmp(r.name, "d3d1", 4);
    }
    CloseHandle(s); g_rangeCount = n;
}
void FindSubmitThread() {
    using Name_t = HRESULT(WINAPI*)(HANDLE, PWSTR*); static auto name = (Name_t)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetThreadDescription");
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 t{ sizeof t };
    for (BOOL ok = Thread32First(s, &t); ok && name; ok = Thread32Next(s, &t)) {
        if (t.th32OwnerProcessID != GetCurrentProcessId()) continue;
        HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, t.th32ThreadID); PWSTR n = nullptr;
        if (h && name(h, &n) >= 0) { if (!wcscmp(n, L"dxvk-submit")) g_submit = t.th32ThreadID; LocalFree(n); }
        if (h) CloseHandle(h);
    }
    CloseHandle(s);
}
void PreTick(float) {
    static double next; const double now = ub::Now(); if (!g_path[0] || now < next) return;
    next = now + 2; t_inside = true;
    if (!g_file && !g_submit) { FindSubmitThread(); Modules(); if (g_submit) { g_file = _wfopen(g_path, L"w"); ub::Log("waitlog: submit thread %lu", g_submit); } }
    else if (g_file) {
        for (const unsigned n = g_n; g_written != n; ++g_written) {
            const Row& r = g_rows[g_written % kRows]; fprintf(g_file, "%.6f,%.3f,%lu,%d,%s,%.3f,%lX", r.at, r.ms, r.thread, r.thread == g_submit, Name(r.call), r.limit, r.result);
            for (uintptr_t a : r.callers) if (a) for (int i = 0; i < g_rangeCount; ++i) if (a >= g_ranges[i].from && a < g_ranges[i].to) { fprintf(g_file, ",%s+%X", g_ranges[i].name, (unsigned)(a - g_ranges[i].from)); break; }
            fprintf(g_file, "\n");
        }
        fflush(g_file);
    }
    t_inside = false;
}
void Ready() {
    if (!g_path[0]) return;
    g_rows = (Row*)VirtualAlloc(nullptr, sizeof(Row) * kRows, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    HMODULE nt = GetModuleHandleA("ntdll.dll"), w = LoadLibraryA("win32u.dll");
    Hook(nt, "NtWaitForSingleObject", (void*)One, (void**)&oOne); Hook(nt, "NtWaitForMultipleObjects", (void*)Many, (void**)&oMany); Hook(nt, "NtDelayExecution", (void*)DelayIt, (void**)&oDelay);
    Hook(nt, "NtWaitForAlertByThreadId", (void*)Alert, (void**)&oAlert); Hook(nt, "NtWaitForKeyedEvent", (void*)Keyed, (void**)&oKeyed);
    HookGraphics(w, std::make_integer_sequence<int, kGraphicsCount>{});
    const MH_STATUS s = MH_ApplyQueued(); ub::Log("waitlog: calls hooked, %s", MH_StatusToString(s));
}
bool Early() { ub::paths::Diagnostic(g_path, "WaitLog"); return true; }
} // namespace
UB_MODULE(waitlog, "HarnessWaitLog", Early, Ready, PreTick, nullptr);
