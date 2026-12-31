// A picture must not wait for Steam.
//
// Steam's overlay (gameoverlayrenderer.dll) sits between the game and the graphics driver. What it draws comes from a second program of Steam. If that
// program sent nothing for 120 ms, the overlay stands still inside every single "show this picture" for up to 10 ms, in the hope that something comes.
// After a break of the game of 60 ms and more that is often one to five pictures of 10 ms, and all of them as long as Steam's program is stuck. Here the
// overlay looks whether something is there and goes on if not. It draws what it had before and takes the new picture as soon as there is one, a moment
// later. Only this one wait is changed, found by the name of its event, and only while the overlay is closed: when it is open the wait keeps the
// overlay itself smooth and nobody plays. See docs/dev/SLOW_FRAMES.md.
#include "../core/core.h"
#include <atomic>
#include <cstdio>
#include <initializer_list>

namespace {
using Wait_t = DWORD(WINAPI*)(HANDLE, DWORD); Wait_t oWait;
using Same_t = BOOL(WINAPI*)(HANDLE, HANDLE); Same_t g_same;
using Open_t = bool(__cdecl*)(); Open_t g_open;              // the overlay's own answer whether it has the mouse, that is whether it is open
HANDLE g_ours;                                               // the event under our own handle
double g_since; unsigned g_pictures;                         // since when Steam's program has been late, only the thread that shows pictures uses these

DWORD WINAPI Wait(HANDLE h, DWORD ms) {
    // Other overlay waits retain their original handles and timeouts.
    if (ms > 100) {
        if (auto* step = ub::Shared().watch.Here()) {
            ub::slow::Scope in(*step, ms == 500 ? "Steam overlay 500 ms wait" : "Steam overlay wait");
            return oWait(h, ms);
        }
        return oWait(h, ms);
    }
    // Asked anew every time, 0.1 us: the overlay may close its handle, and Windows gives the same number to the next object, which must really be waited for.
    if (!ms || !g_same(h, g_ours)) return oWait(h, ms);
    static bool said; if (!said) { said = true; ub::Log("overlay: pictures do not wait for Steam's overlay any more, the wait was up to %lu ms", ms); }
    if (g_open()) {
        ub::slow::Scope in(ub::Shared().watch.render, "Steam overlay paint");
        g_pictures = 0; return oWait(h, ms);
    }
    const DWORD r = oWait(h, 0);
    if (r == WAIT_TIMEOUT) { if (!g_pictures++) g_since = ub::Now(); }
    else if (g_pictures) {
        static int told; const double s = ub::Now() - g_since; if (s > .2 && ++told <= 40) ub::Log("overlay: Steam's program was late for %.1f s, %u pictures went on without it", s, g_pictures);
        g_pictures = 0;
    }
    return r;
}
bool g_late = false;
bool Later(const char* why) {                                 // the overlay may have been loaded this very moment and make its events next
    static int tries; if (++tries < 10) return false;
    ub::Log("overlay: this version of Steam's overlay is unknown (%s), left alone", why); return true;
}
// True when there is nothing more to do.
bool Install(HMODULE overlay) {
    g_same = (Same_t)GetProcAddress(GetModuleHandleA("kernelbase.dll"), "CompareObjectHandles");
    for (const char* form : { "GameOverlay_VGUIPaintingCompleted_%lu-IPCWrapper", "GameOverlay_VGUIPaintingCompleted_%lu" }) {
        char name[80]; sprintf_s(name, form, GetCurrentProcessId()); if (!g_ours) g_ours = OpenEventA(SYNCHRONIZE, FALSE, name);
    }
    g_open = (Open_t)GetProcAddress(overlay, "SteamOverlayIsUsingMouse");
    if (!g_ours || !g_open) return Later(g_ours ? "does not say when it is open" : "no event");
    if (!g_same || !ub::HookImport("KERNEL32.dll", "WaitForSingleObject", (void*)Wait, (void**)&oWait, overlay)) return Later(g_same ? "no such call" : "old Windows");
    ub::Log("overlay: Steam's overlay found, %s", g_late ? "loaded after the start" : "there from the start"); return true;
}

// Windows says when a module is loaded, so nobody has to ask again and again whether the overlay has come.
struct Name { USHORT bytes, room; const wchar_t* text; };
struct Loaded { ULONG flags; const Name *path, *file; void* base; ULONG size; };
using Register_t = LONG(NTAPI*)(ULONG, void(CALLBACK*)(ULONG, const Loaded*, void*), void*, void**);
std::atomic<bool> g_come{ false }; bool g_wanted;
bool Is(const Name* n) { constexpr wchar_t want[] = L"gameoverlayrenderer.dll"; return n && n->bytes == sizeof want - 2 && !_wcsnicmp(n->text, want, sizeof want / 2 - 1); }
void CALLBACK OnModule(ULONG reason, const Loaded* m, void*) { if (reason == 1 && Is(m->file)) g_late = g_come = true; }       // inside the loader: note it, no more

bool Early() {
    g_wanted = ub::CfgBool("Render", "NeverWaitForOverlay", true); if (!g_wanted) return true;
    static void* cookie; auto reg = (Register_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "LdrRegisterDllNotification"); if (reg) reg(0, OnModule, nullptr, &cookie);
    return true;
}
void Ready() { if (g_wanted && !g_late && GetModuleHandleA("gameoverlayrenderer.dll")) g_come = true; }                             // else: started without Steam, or its overlay is off
void PreTick(float) {
    if (!g_come.load(std::memory_order_relaxed)) return;
    static double next; const double now = ub::Now(); if (now < next) return;
    next = now + 1; HMODULE overlay = GetModuleHandleA("gameoverlayrenderer.dll"); if (!overlay || Install(overlay)) g_come = false;
}
} // namespace
UB_MODULE(overlayWait, "OverlayWait", Early, Ready, PreTick, nullptr);
