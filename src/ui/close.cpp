// Alt+F4 (or closing the window) while the game starts or loads: the engine loses window messages at some points of loading, and the game goes on.
// Remember the wish, and one second later, if the game has not started to quit, ask it to with its own function.
#include "../core/core.h"

namespace {
double g_asked;
WNDPROC oProc;
LRESULT CALLBACK Proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    if (message == WM_CLOSE) g_asked = ub::Now();
    return oProc(w, message, a, b);
}
void After(float) {
    if (!g_asked || ub::Now() - g_asked < 1) return;
    g_asked = 0;
    if (ub::Global<int>(0x2020780)) return;                         // GIsRequestingExit
    ub::Log("close: the request was lost while loading, quitting now");
    ((void(__cdecl*)(int))0x10ECE40)(0);                            // appRequestExit(false)
}
bool Early() { return ub::HookFn(0x416C10, (void*)Proc, (void**)&oProc, "\x53\x8B\x5C\x24\x0C", 5, "window procedure"); }
}
UB_MODULE(close_request, "CloseRequest", Early, nullptr, nullptr, After);
