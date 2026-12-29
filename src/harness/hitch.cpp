// Test runs only: single long pictures at random moments, and what every picture's time was spent on.
//   UNBOUND_Harness_PaceLog=<file>   one record of 32-bit floats per picture: see Record. Read with scripts\pacelog.py of the lab.
//   UNBOUND_Harness_Hitch=<mask>     1 the game thread computes for a while, 2 the render thread, 4 both at once. Of several, one is drawn each time.
//   HitchMin, HitchMax               length in ms (20, 80). HitchEvery: seconds between two on average (1), each time 0.5 to 1.5 times as long.
//   HitchRow                         up to so many long pictures one after the other (1), HitchGap: up to so many normal ones between them (0).
//   HitchFront                       up to so many long pictures each time the game comes back to the front (0), on the game thread.
//   HitchFrom                        seconds after the first picture (10).
//   HitchArms=<mask>                 changes the settings every HitchArm seconds (20): 1 Anti-Lag, 2 the limit of 500, 4 LateInput. The others stay as they are.
//   UNBOUND_Harness_PaceTry=<list>   ways out of the state in which the screen keeps the images (pace.h), hexadecimal, separated by commas: one after 0.3 s, the
//                                    next 1 s later if it did not help, every new stretch begins with the next one. Needs FreeStuckPace=0. 0 waits. Our window: 40000000
//                                    one line shorter and back, 41000000 one line lower and back, 42000000 only told that its frame changed, 43000000 one line lower
//                                    for 0.2 s. A window on top for 0.2 s: 44000000 of 2 x 2 points, 45000000 of 64 x 64.
// Off unless one of them is set: no hooks, no cost.
#include "../core/paths.h"
#include "../core/core.h"
#include "../rate/pace.h"
#include "../render/present.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <intrin.h>

namespace ub { bool TourPreview(const char*, const char*); }
namespace {
struct Record { float at, ms, limit, late, before, fence, part[pace::kParts], arm, hitch, kind; };
ub::paths::Path g_path; FILE* g_file; int g_mask, g_arms, g_arm; double g_min, g_max, g_every, g_from, g_perArm, g_begun, g_nextHitch, g_nextArm; unsigned g_seed; int g_count, g_row, g_gap, g_left, g_pause, g_atFront;
float g_hitch, g_kind; std::atomic<int> g_renderMs{ 0 };
decltype(ub::Shared().onPresent) g_before;

double Random() { g_seed = g_seed * 1103515245 + 12345; return (g_seed >> 16 & 0x7FFF) / 32768.0; }
void Compute(double seconds) { for (const double end = ub::Now() + seconds; ub::Now() < end;) _mm_pause(); }
void Presenting(IDirect3DDevice9* d, bool after) {
    if (g_before) g_before(d, after);
    if (!after) if (const int us = g_renderMs.exchange(0)) Compute(us * 1e-6);
}
void Arm(int arm) {
    g_arm = arm;
    if (g_arms & 1) ub::TourPreview("AntiLag", arm & 1 ? "1" : "0"); if (g_arms & 2) ub::TourPreview("Limit", arm & 2 ? "500" : "0"); if (g_arms & 4) ub::TourPreview("LateInput", arm & 4 ? "1" : "0");
    ub::Log("hitch: Anti-Lag %d, limit %d, late input %d, %d long pictures so far", arm & 1, arm & 2 ? 500 : 0, arm >> 2 & 1, g_count);
}
unsigned g_try[16]; int g_tries, g_firstTry; double g_heldSince, g_triedAt; int g_tried; HWND g_window;
void Try(const pace::Picture& p) {
    static double undo; static int undoKind; static RECT was; static HWND tiny;
    if (undo && p.at >= undo) {
        undo = 0; if (undoKind == 3) SetWindowPos(GetForegroundWindow(), nullptr, was.left, was.top, 0, 0, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE); else ShowWindow(tiny, SW_HIDE);
        ub::Log("try: %X taken back, %.2f ms per picture", 0x40 + undoKind, p.ms);
    }
    static int fast; const bool held = p.ms > 4 && p.ms < 100 && p.part[pace::Acquire] + p.part[pace::Present] + p.part[pace::Release] > .6f * p.ms;
    if (held) fast = 0; else if (++fast >= 20 && g_heldSince) {
        if (g_tried) { ub::Log("try: free %.0f ms after the last try", (p.at - g_triedAt) * 1000); ++g_firstTry; }
        g_heldSince = 0; g_tried = 0;
    }
    if (!held) return;
    if (!g_heldSince) { g_heldSince = p.at; return; }
    if (p.at - g_heldSince < .3 || g_tried && p.at - g_triedAt < 1 || g_tried >= g_tries) return;
    const unsigned what = g_try[(g_firstTry + g_tried) % g_tries]; ++g_tried; g_triedAt = p.at; ub::Log("try: %X, number %d, stuck for %.2f s, %.2f ms per picture", what, g_tried, p.at - g_heldSince, p.ms);
    if (what >> 28 == 4) {
        HWND w = GetForegroundWindow(); RECT r; GetWindowRect(w, &r); const int x = r.left, y = r.top, wide = r.right - r.left, high = r.bottom - r.top; const UINT f = SWP_NOZORDER | SWP_NOACTIVATE;
        const int kind = what >> 24 & 15;
        if (kind >= 3) {                                                                                         // for 0.2 s: 3 one line lower, 4 a window of 2 x 2 points on top, 5 of 64 x 64
            undo = p.at + .2; undoKind = kind; was = r;
            if (kind == 3) { SetWindowPos(w, nullptr, x, y + 1, 0, 0, f | SWP_NOSIZE); return; }
            if (!tiny) { tiny = CreateWindowExA(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, "Static", "", WS_POPUP, 0, 0, 2, 2, nullptr, nullptr, nullptr, nullptr); SetLayeredWindowAttributes(tiny, 0, 1, LWA_ALPHA); }
            const int size = kind == 4 ? 2 : 64; SetWindowPos(tiny, HWND_TOPMOST, x + wide / 2, y + high / 2, size, size, SWP_NOACTIVATE | SWP_SHOWWINDOW); return;
        }
        if (kind == 0) SetWindowPos(w, nullptr, x, y, wide, high - 1, f);                                       // one line shorter and back
        if (kind == 1) SetWindowPos(w, nullptr, x, y + 1, 0, 0, f | SWP_NOSIZE);                                 // one line lower and back
        SetWindowPos(w, nullptr, x, y, wide, high, f | (kind == 0 || kind == 2 ? SWP_FRAMECHANGED : 0));         // 2: only told that its frame changed
    }
}
void Picture(const pace::Picture& p) {
    if (g_tries) Try(p);
    if (!g_begun) { g_begun = p.at; ub::Log("hitch: the first picture at %.6f s of the performance counter", p.at); }
    if (g_file) {
        Record r{ float(p.at - g_begun), p.ms, p.limit, p.late, p.before, p.fence, {}, (float)g_arm, g_hitch, g_kind }; memcpy(r.part, p.part, sizeof r.part);
        fwrite(&r, sizeof r, 1, g_file);
    }
    g_hitch = g_kind = 0;
}
void PreTick(float) {
    if (g_atFront) {
        static bool was = true; static int left; DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid); const bool front = pid == GetCurrentProcessId();
        if (front && !was) left = (int)(Random() * (g_atFront + 1));
        was = front; if (left > 0) { --left; const double s = (g_min + (g_max - g_min) * Random()) / 1000; ++g_count; g_hitch = float(s * 1000); g_kind = 8; Compute(s); }
    }
    if (!g_mask || !g_begun) return;
    const double now = ub::Now(), t = now - g_begun; if (t < g_from) return;
    if (g_arms && t >= g_nextArm) {
        static int step; int arm = 0;                                                                   // all combinations of the wanted ones, in turns
        for (int bit = 0, k = step; bit < 3; ++bit) if (g_arms >> bit & 1) { arm |= (k & 1) << bit; k >>= 1; }
        ++step; Arm(arm); g_nextArm = t + g_perArm; g_nextHitch = t + g_every; g_left = 0;
    }
    if (g_left > 0 && g_pause-- > 0) return;
    if (g_left <= 0) {
        if (t < g_nextHitch) return;
        g_left = 1 + (int)(Random() * g_row);
    }
    if (--g_left > 0) g_pause = (int)(Random() * (g_gap + 1)); else g_nextHitch = ub::Now() - g_begun + g_every * (.5 + Random());
    int kinds[3], n = 0; for (int k = 1; k <= 4; k *= 2) if (g_mask & k) kinds[n++] = k;
    if (!n) return;
    const int kind = kinds[(int)(Random() * n)]; const double s = (g_min + (g_max - g_min) * Random()) / 1000; ++g_count;
    g_hitch = float(s * 1000); g_kind = (float)kind;
    if (kind != 1) g_renderMs = (int)(s * 1e6);
    if (kind != 2) Compute(s);
}
bool Early() {
    ub::paths::Diagnostic(g_path, "PaceLog"); g_mask = ub::CfgInt("Harness", "Hitch", 0);
    char list[160]; ub::CfgStr("Harness", "PaceTry", "", list, sizeof list);
    for (char* at = list; *at && g_tries < 16;) { g_try[g_tries++] = strtoul(at, &at, 16); while (*at == ',' || *at == ' ') ++at; }
    if (!g_path[0] && !g_mask && !g_tries) return true;
    g_min = ub::CfgFloat("Harness", "HitchMin", 20); g_max = ub::CfgFloat("Harness", "HitchMax", 80); g_every = ub::CfgFloat("Harness", "HitchEvery", 1); g_from = ub::CfgFloat("Harness", "HitchFrom", 10);
    g_row = ub::CfgInt("Harness", "HitchRow", 1); g_atFront = ub::CfgInt("Harness", "HitchFront", 0); g_gap = ub::CfgInt("Harness", "HitchGap", 0);
    g_arms = ub::CfgInt("Harness", "HitchArms", 0); g_perArm = ub::CfgFloat("Harness", "HitchArm", 20); g_seed = GetTickCount();
    if (g_path[0] && (g_file = _wfopen(g_path, L"wb"))) setvbuf(g_file, nullptr, _IOFBF, 1 << 16);
    ub::Shared().onPicture = Picture;
    return true;
}
void Ready() { if (g_mask & 6) { g_before = ub::Shared().onPresent; ub::Shared().onPresent = Presenting; } }
} // namespace
UB_MODULE(hitch, "HarnessHitch", Early, Ready, PreTick, nullptr);
