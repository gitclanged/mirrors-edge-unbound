// Offline test: only the overlay's wait for its own program is shortened, and what is there is still taken.
#include "../src/render/overlay_wait.cpp"
#include <cstdlib>
static int fails; static bool open; static bool __cdecl IsOpen() { return open; }
static void Check(const char* what, DWORD got, DWORD want, double ms, double from, double to) {
    const bool ok = got == want && ms >= from && ms <= to; fails += !ok; printf("%-4s %-50s result %lX, %.2f ms\n", ok ? "ok" : "FAIL", what, got, ms);
}
static DWORD WINAPI LongWait(HANDLE h, DWORD ms) {
    auto& watch = ub::Shared().watch;
    if (h != g_ours || ms != 500 || strcmp(watch.game.load(), "Steam overlay 500 ms wait")) ++fails;
    return WAIT_TIMEOUT;
}
int main() {
    char name[80]; sprintf_s(name, "GameOverlay_VGUIPaintingCompleted_%lu", GetCurrentProcessId());
    HANDLE theirs = CreateEventA(nullptr, FALSE, FALSE, name), other = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    oWait = WaitForSingleObject; g_open = IsOpen; g_ours = OpenEventA(SYNCHRONIZE, FALSE, name); g_same = (Same_t)GetProcAddress(GetModuleHandleA("kernelbase.dll"), "CompareObjectHandles");
    auto run = [](HANDLE h, DWORD ms, double& took) { const double t = ub::Now(); const DWORD r = Wait(h, ms); took = (ub::Now() - t) * 1000; return r; };
    // 50 ms asked, or almost none. Wide limits: a server gives a timer back a whole tick early and is often busy.
    double ms; DWORD r;
    r = run(other, 50, ms); Check("another event, nothing there", r, WAIT_TIMEOUT, ms, 25, 500);
    r = run(theirs, 50, ms); Check("the overlay's, nothing there", r, WAIT_TIMEOUT, ms, 0, 20);
    SetEvent(theirs); r = run(theirs, 50, ms); Check("the overlay's, a picture is there", r, WAIT_OBJECT_0, ms, 0, 20);
    r = run(theirs, 50, ms); Check("taken once only", r, WAIT_TIMEOUT, ms, 0, 20);
    r = run(other, 50, ms); Check("another event again", r, WAIT_TIMEOUT, ms, 25, 500);
    SetEvent(other); r = run(other, INFINITE, ms); Check("another event, without a limit", r, WAIT_OBJECT_0, ms, 0, 20);
    open = true; r = run(theirs, 50, ms); Check("the overlay is open: its own wait stays", r, WAIT_TIMEOUT, ms, 25, 500);
    SetEvent(theirs); r = run(theirs, 50, ms); Check("open, a picture is there", r, WAIT_OBJECT_0, ms, 0, 20);
    open = false; r = run(theirs, 50, ms); Check("closed again", r, WAIT_TIMEOUT, ms, 0, 20);
    // The overlay closes its handle, and Windows gives the same number to something else: that has to be waited for.
    CloseHandle(theirs); HANDLE next = nullptr; for (int i = 0; i < 1000 && next != theirs; ++i) next = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    if (next != theirs) { ++fails; puts("FAIL the number did not come again"); } else { r = run(next, 50, ms); Check("another object under the old number", r, WAIT_TIMEOUT, ms, 25, 500); }
    constexpr wchar_t yes[] = L"GameOverlayRenderer.dll", no[] = L"GameOverlayRenderer64.dll"; const Name a{ sizeof yes - 2, sizeof yes, yes }, b{ sizeof no - 2, sizeof no, no };
    Loaded m{ 0, &b, &b, nullptr, 0 }; OnModule(1, &m, nullptr); if (g_come) { ++fails; puts("FAIL another module taken for the overlay"); }
    m.file = &a; OnModule(2, &m, nullptr); if (g_come) { ++fails; puts("FAIL unloading taken for loading"); }
    OnModule(1, &m, nullptr); if (!g_come) { ++fails; puts("FAIL the overlay not noticed"); } else puts("ok   the overlay is noticed when it is loaded");
    g_come = false; Early(); if (g_come) { ++fails; puts("FAIL noticed too early"); }
    auto& watch = ub::Shared().watch;
    watch.ticks.id = GetCurrentThreadId();
    oWait = LongWait;
    if (Wait(g_ours, 500) != WAIT_TIMEOUT || strcmp(watch.game.load(), "game loop")) ++fails;
    return fails;
}
