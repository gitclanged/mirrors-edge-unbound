// link: user32.lib
// Drive the display listener without creating a window, enumerating outputs or launching a thread.
#include "../src/core/core.h"
#include <cstdio>
static WINEVENTPROC location;
static int timers;
static HWINEVENTHOOK Watch(DWORD e, DWORD, HMODULE, WINEVENTPROC callback, DWORD process, DWORD, DWORD) {
    if (e == EVENT_OBJECT_LOCATIONCHANGE && process == GetCurrentProcessId()) location = callback;
    return (HWINEVENTHOOK)1;
}
#define UB_DEVICE_TEST
constexpr DWORD g_sh_tonemap_hdr[]{0};
#define SetWinEventHook Watch
#define RegisterClassA(...) ((ATOM)1)
#define CreateWindowExA(...) ((HWND)2)
#define GetMessageA(...) 0
#define SetTimer(...) (++timers)
#define MonitorFromWindow(...) ((HMONITOR)17)
#include "../src/render/hdr.cpp"
namespace ub {
HMODULE Self() { return nullptr; }
bool PrecisionHasDxvkOutput() { return false; }
float PrecisionNativeDitherStep8() { return 0; }
void PrecisionPushDxvkOutput(float, int) {}
int PrecisionGetDxvkOutputStatus() { return 0; }
}
int main() {
    using namespace ub;
    const HWND game = (HWND)3;
    g_dxgiTried = true;
    g_askedMonitor = (HMONITOR)9;
    g_asked = 1; g_askedSeen = 0;
    OnHdrDeviceReady(nullptr, game, false, D3DFMT_UNKNOWN);
    AskWindows(nullptr);
    if (location) {
        location(nullptr,EVENT_OBJECT_LOCATIONCHANGE,(HWND)4,OBJID_WINDOW,0,0,0);
        location(nullptr,EVENT_OBJECT_LOCATIONCHANGE,game,OBJID_CURSOR,0,0,0);
        location(nullptr,EVENT_OBJECT_LOCATIONCHANGE,game,OBJID_WINDOW,0,0,0);
    }
    printf("window timers %d, reset synchronized %d\n", timers, g_askedMonitor == g_lastMonitor && g_askedSeen == g_asked);
    return timers != 1 || g_askedMonitor != g_lastMonitor || g_askedSeen != g_asked;
}
