// Test runs only: Steam's second program, which draws for its overlay, falls silent.
//   UNBOUND_Harness_OverlaySilent=<seconds>   for so long the overlay's message "your picture is shown" does not leave the game, once every 20 s.
// Its program waits for that message before it draws the next one. It draws again by itself after a while, so the pace is stuck for about 0.5 s of every 2 s.
//   UNBOUND_Harness_OverlayGone=<seconds>     the same rhythm, but the overlay does not see that a new picture has come, as if its program were gone:
// every look and every wait for it runs into its time limit. Off unless one of them is set: no hooks, no cost.
#include "../core/core.h"
#include <atomic>
#include <cmath>
#include <cstdio>

namespace {
using Set_t = BOOL(WINAPI*)(HANDLE); Set_t oSet; using Same_t = BOOL(WINAPI*)(HANDLE, HANDLE); Same_t g_same;
using Wait_t = DWORD(WINAPI*)(HANDLE, DWORD); Wait_t oWait;
double g_seconds; bool g_gone; HANDLE g_shown, g_painted, g_never; std::atomic<bool> g_silent{ false }; std::atomic<int> g_held{ 0 };
BOOL WINAPI Set(HANDLE h) { if (g_silent && g_same(h, g_shown)) { ++g_held; return TRUE; } return oSet(h); }
DWORD WINAPI Wait(HANDLE h, DWORD ms) { if (g_silent && g_same(h, g_painted)) { ++g_held; return oWait(g_never, ms); } return oWait(h, ms); }
// Before overlay_wait.cpp puts its own hook on top of this one, which it does in the first tick.
void Ready() {
    g_seconds = ub::CfgFloat("Harness", "OverlayGone", 0); g_gone = g_seconds > 0; if (!g_gone) g_seconds = ub::CfgFloat("Harness", "OverlaySilent", 0);
    if (g_seconds <= 0) return;
    char name[80]; sprintf_s(name, "GameOverlay_InGameRenderingCompleted_%lu-IPCWrapper", GetCurrentProcessId()); g_shown = OpenEventA(EVENT_MODIFY_STATE, FALSE, name);
    g_same = (Same_t)GetProcAddress(GetModuleHandleA("kernelbase.dll"), "CompareObjectHandles"); HMODULE overlay = GetModuleHandleA("gameoverlayrenderer.dll");
    sprintf_s(name, "GameOverlay_VGUIPaintingCompleted_%lu-IPCWrapper", GetCurrentProcessId()); g_painted = OpenEventA(SYNCHRONIZE, FALSE, name); g_never = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (!g_shown || !g_painted || !g_same || !overlay || !(g_gone ? ub::HookImport("KERNEL32.dll", "WaitForSingleObject", (void*)Wait, (void**)&oWait, overlay) : ub::HookImport("KERNEL32.dll", "SetEvent", (void*)Set, (void**)&oSet, overlay))) { ub::Log("overlay silent: not possible here"); g_seconds = 0; }
}
void PreTick(float) {
    if (g_seconds <= 0) return;
    static double begun = ub::Now(); const double t = ub::Now() - begun; const bool silent = t > 20 && fmod(t, 20) < g_seconds;
    if (silent == g_silent) return;
    g_silent = silent; if (!silent && !g_gone && g_held) oSet(g_shown);                                  // the message it missed
    ub::Log("overlay silent: %s, %d messages or looks held back", silent ? "begins" : "ends", g_held.exchange(0));
}
} // namespace
UB_MODULE(overlaySilent, "HarnessOverlaySilent", nullptr, Ready, PreTick, nullptr);
