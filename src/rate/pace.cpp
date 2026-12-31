// Where the time of every picture goes, and a line in the log when the pace gets stuck: long pictures in a row while nobody works.
#include "../core/paths.h"
#include "pace.h"
#include <atomic>
#include <cstdio>
#include <cstring>


namespace {
using namespace pace;
struct Times { uint32_t size, count; std::atomic<uint32_t> value[kParts]; };
uint32_t g_last[kParts]; double g_lastAt; float g_toMs; Watcher g_watch; int g_said;

void Read(Picture& p) {
    auto t = (const Times*)ub::Shared().paceTimes;
    if (!t || t->count < kParts) return;
    if (!g_toMs) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_toMs = 1000.0f / f.QuadPart; }
    for (int i = 0; i < kParts; ++i) {
        const uint32_t v = t->value[i].load(std::memory_order_relaxed), d = v - g_last[i];      // wraps around, the difference is right
        g_last[i] = v; p.part[i] = i < Pictures ? d * g_toMs : (float)d;
    }
}
// What else could hold the pictures: since when the game is in front, and which windows of other programs lie over it. Asked once per stretch.
// Only the kind of window and its program are written down, never a title.
void Around(char* out, size_t cap) {
    HWND front = GetForegroundWindow(); DWORD pid = 0; GetWindowThreadProcessId(front, &pid); const bool mine = pid == GetCurrentProcessId();
    const DWORD now = GetTickCount(), came = ub::Shared().frontCame, left = ub::Shared().frontLeft; int n = sprintf_s(out, cap, "The game is %s", mine ? "in front" : "NOT in front");
    if (const DWORD since = mine ? came : left) n += sprintf_s(out + n, cap - n, " since %.1f s", (now - since) / 1000.0);
    if (!mine) return;
    RECT own, r, both; GetWindowRect(front, &own); int over = 0, asked = 0;
    using Get_t = HRESULT(WINAPI*)(HWND, DWORD, void*, DWORD); auto get = (Get_t)GetProcAddress(GetModuleHandleA("dwmapi.dll"), "DwmGetWindowAttribute");
    for (HWND w = GetWindow(front, GW_HWNDPREV); w && ++asked < 500; w = GetWindow(w, GW_HWNDPREV)) {
        DWORD hidden = 0, whose = 0; GetWindowThreadProcessId(w, &whose); if (whose == GetCurrentProcessId() || !IsWindowVisible(w) || !GetWindowRect(w, &r) || !IntersectRect(&both, &own, &r) || get && SUCCEEDED(get(w, 14, &hidden, sizeof hidden)) && hidden) continue;       // 14: DWMWA_CLOAKED
        char kind[64] = "?"; ub::paths::Path path = L"?"; GetClassNameA(w, kind, sizeof kind); DWORD len = _countof(path);
        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, whose)) { if (!QueryFullProcessImageNameW(h, 0, path, &len)) path[0] = 0; CloseHandle(h); }
        const wchar_t* file = wcsrchr(path, L'\\'); if (++over <= 4 && n < (int)cap - 160) n += sprintf_s(out + n, cap - n, "%s %.40s of %.40s, %ldx%ld", over == 1 ? ", over it:" : ",", kind, ub::paths::Utf8(file ? file + 1 : path).text, r.right - r.left, r.bottom - r.top);
    }
    if (!over) sprintf_s(out + n, cap - n, ", nothing over it"); else if (over > 4) sprintf_s(out + n, cap - n, " and %d more", over - 4);
}
void Say(const Watcher& w, int what) {
    static char around[640]; if (what == Watcher::Noticed) { Around(around, sizeof around); return; }
    const double n = w.count; auto per = [&](int part) { return w.part[part] / n; };
    if (++g_said <= 40) ub::Log("pace: stuck for %.2f s%s, %d pictures of %.2f ms, before that %.2f ms. Of each: show %.2f, screen gives the image back %.2f, next image %.2f, Anti-Lag %.2f and %.2f, "
        "hand over %.2f, card %.2f, idle card %.2f, late input %.2f, limit %.2f. Shortest %.2f, longest %.2f, neighbours %.2f. When it began: %s", w.last - w.from, what == Watcher::Ended ? "" : " and it goes on", w.count, w.sum / n, w.usual, per(Present), per(Release), per(Acquire),
        per(Input), per(Marker), per(Submit), per(Card), per(CardIdle), w.late / n, w.limit / n, w.least, w.most, w.Neighbours(), around);
}
// The way out: for 0.5 s a window of 2 x 2 points that nobody can see lies over the game. Windows then puts the picture together itself, the game runs at
// its full pace at once, and when the little window is gone the direct way begins anew, mostly at the full rate. Not always: the screen can begin at its
// slowest again (numbers in docs/dev/SLOW_FRAMES.md). Then the same is tried again 0.3 s later, up to five times (pace.h).
// The game stays in front, nothing is queued, and no picture is held back by us. If the player leaves the game meanwhile, nothing is concluded.
constexpr double kCover = 0.5;
bool g_way; Kept g_kept; HWND g_little; double g_until, g_began, g_freed; float g_wasMs; DWORD g_coverAt;
bool Cover(const Picture& p) {
    HWND w = GetForegroundWindow(); DWORD pid = 0; GetWindowThreadProcessId(w, &pid); MONITORINFOEXA m; m.cbSize = sizeof m; RECT r; DEVMODEA mode{}; mode.dmSize = sizeof mode;
    if (pid != GetCurrentProcessId() || !GetWindowRect(w, &r) || !GetMonitorInfoA(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &m) || !EqualRect(&r, &m.rcMonitor)) return false;      // only when it fills the screen
    const double refresh = EnumDisplaySettingsA(m.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1 ? 1000.0 / mode.dmDisplayFrequency : 0;
    if (!Kept::TooSlow(p.ms, g_watch.usual, refresh)) return false;
    if (!g_little) {
        g_little = CreateWindowExA(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, "Static", "", WS_POPUP, 0, 0, 2, 2, nullptr, nullptr, nullptr, nullptr);
        if (!g_little || !SetLayeredWindowAttributes(g_little, 0, 1, LWA_ALPHA)) return false;
    }
    return SetWindowPos(g_little, HWND_TOPMOST, (r.left + r.right) / 2, (r.top + r.bottom) / 2, 2, 2, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
bool LeftDuringCover() {
    // Smooth can report focus changes late, or be absent altogether.
    const DWORD left = ub::Shared().frontLeft;
    if (left && (int)(left - g_coverAt) > 0) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid != GetCurrentProcessId();
}
void WayOut(const Picture& p) {
    static int told;
    // The message that the player left can be a second late (smooth.cpp), so its time counts: the one from before the return is not meant.
    if ((g_until || g_kept.asked) && LeftDuringCover()) { if (g_until) ShowWindow(g_little, SW_HIDE); g_until = 0; g_kept.Forget(p); return; }
    if (g_until) {
        if (Kept::Held(p)) g_freed = 0; else if (!g_freed) g_freed = p.at;
        if (p.at < g_until) return;
        ShowWindow(g_little, SW_HIDE); g_until = 0; if (!g_freed) g_freed = p.at; g_kept.Acted(p, g_wasMs); return;
    }
    const int what = g_kept.Next(p);
    if (what == Kept::Helped || what == Kept::Failed) { DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid); if (pid != GetCurrentProcessId()) { g_kept.Forget(p); return; } }
    if (what == Kept::Act && Cover(p)) { g_until = p.at + kCover; g_coverAt = GetTickCount(); g_wasMs = p.ms; g_freed = 0; if (g_kept.tries == 1) g_began = p.at - Kept::kRow * p.ms / 1000; }
    if (what == Kept::Helped && ++told <= 40) ub::Log("pace: the screen kept the images, %.2f ms per picture, free again %.2f s after it began, tries: %d", g_kept.stuck, g_freed - g_began, g_kept.tries);
    if (what == Kept::Failed && ++told <= 40) ub::Log("pace: the screen keeps the images, %.2f ms per picture, and the way out did not help, tries: %d%s", g_kept.stuck, g_kept.tries, g_kept.failed < Kept::kFailures ? "" : ". Not tried again");
}
bool Early() { g_way = ub::CfgBool("Render", "FreeStuckPace", true); return true; }
}
UB_MODULE(pace, "Pace", Early, nullptr, nullptr, nullptr);
void ub::PicturePace(double limit, double late, double before, double fence) {
    Picture p{}; p.at = Now(); p.ms = float((p.at - g_lastAt) * 1000);
    p.limit = float(limit * 1000); p.late = float(late * 1000); p.before = float(before * 1000); p.fence = float(fence * 1000);
    Read(p); if (!g_lastAt) p.ms = 0;
    g_lastAt = p.at;
    auto& cost = Shared().frameCosts;
    cost.limit = p.limit; cost.late = p.late; cost.input = p.before; cost.renderWait = p.fence;
    if (g_toMs && Shared().paceTimes) {
        cost.gpuWait = p.part[Latency]; cost.gpuQueue = p.part[Card]; cost.driverPresent = p.part[Present];
        cost.flush = p.part[Flush]; cost.acquireFront = p.part[AcquireFront]; cost.antiLag = p.part[Input];
        cost.marker = p.part[Marker]; cost.release = p.part[Release]; cost.acquire = p.part[Acquire]; cost.submit = p.part[Submit];
        // These are completed waits for work, not hardware utilisation.
        cost.submitIdle = p.part[SubmitIdle]; cost.queueIdle = p.part[CardIdle]; cost.presents = int(p.part[Pictures]);
    }
    if (const int what = g_watch.Next(p, ub::Shared().vsync)) Say(g_watch, what);
    if (g_way && !ub::Shared().vsync || g_until) WayOut(p);
    if (ub::Shared().onPicture) ub::Shared().onPicture(p);
}
