// Test runs only: starts a level the way the menu does.
//   UNBOUND_Harness_Start=<url>  for example "TT_EdgeA01_p?Game=TdGame.TdSPTimeTrialGame?Stretch=ETTS_EdgeA01"
//   UNBOUND_Harness_CheckFlyby=1 observes a direct lab.FLYBY launch. The
//   scripted camera keeps movement disabled even when Escape is complete.
// The game ignores the game mode of a level that comes from its settings file. A time trial then runs in story mode: no race, wrong light, parts missing.
// So the game opens its main menu, and this gives it the menu's own command ("start <url>") and starts the race with Enter. ub::LevelReady tells the
// other test tools when the game mode is right, every part of the level is there and the player may move. "start: ready" goes to the log.
#include "../core/script.h"
#include "start.h"
#include <cstring>
#include <cwchar>

#include "events.h"
namespace {
wchar_t g_url[400], g_mode[64]; bool g_sent, g_ready; double g_since; void* g_menu; int g_parts;
bool g_flyby;
struct String { const wchar_t* data; int num, max; };

int NameIndex(const wchar_t* s) {
    char** n = ub::Global<char**>(0x204E7D8); int c = ub::Global<int>(0x204E7DC);
    for (int i = 0; i < c; ++i) if (n[i] && _wcsicmp((wchar_t*)(n[i] + 0x10), s) == 0) return i;
    return 0;
}
char* Controller() {
    char* e = ub::Global<char*>(0x1FF8B20); if (!e || ub::At<int>(e, 0x2C0) < 1) return nullptr;
    char* lp = **(char***)(e + 0x2BC); return lp ? ub::At<char*>(lp, 0x40) : nullptr;
}
char* WorldInfo() {
    char* w = ub::Global<char*>(0x1FFBCA4); char* l = w ? ub::At<char*>(w, 0x50) : nullptr; char** a = l ? ub::At<char**>(l, 0x3C) : nullptr; return a ? a[0] : nullptr;
}
void* Pawn(char* pc) { static int at = -1; if (at < 0) at = ub::FieldOffset(ub::ClassOf(pc), "Pawn"); return at >= 0 ? ub::At<void*>(pc, at) : nullptr; }
const wchar_t* NameOf(void* o) { return o ? (const wchar_t*)(ub::Global<char**>(0x204E7D8)[ub::At<int>(o, 0x2C)] + 0x10) : L"?"; }
const wchar_t* Mode() {
    char* wi = WorldInfo(); static int game = -1; if (wi && game < 0) game = ub::FieldOffset(ub::ClassOf(wi), "Game");
    void* g = wi && game >= 0 ? ub::At<void*>(wi, game) : nullptr; return g ? NameOf(ub::ClassOf(g)) : L"?";
}
void Tick(float dt) {
    if (g_flyby) {
        if (g_ready) return;
        char* wi = WorldInfo();
        if (wi != g_menu) { g_menu = wi; g_since = 0; }
        if (!wi || ub::At<float>(wi, 0xC34) < 8 || !ub::LevelReady(true) || !g_parts) { g_since = 0; return; }
        g_since += dt;
        if (g_since <= .5) return;
        char path[128];
        ub::ObjectPath(ub::Global<void*>(0x1FFBCA4), path, sizeof path);
        if (_strnicmp(path, "Escape_p.", 9)) { g_since = 0; return; }
        g_ready = true;
        ub::Log("start: ready, %ls, %d parts, level %.1f s old (flyby)", Mode(), g_parts, ub::At<float>(wi, 0xC34));
        return;
    }
    char* pc = Controller(); if (!pc || g_ready) return;
    if (pc != g_menu) { g_menu = pc; g_since = 0; }
    g_since += dt;
    if (g_url[0] && !g_sent) {
        if (g_since < 1) return;                                         // the menu needs a moment until it takes commands
        wchar_t c[440]; swprintf_s(c, L"start %s", g_url); g_sent = true; g_since = 0; ub::Log("start: %ls", c);
        String command{ c, (int)wcslen(c) + 1, (int)wcslen(c) + 1 }, answer{};
        ((String*(__thiscall*)(void*, String*, const String*, int))ub::VT(pc, 0x118))(pc, &answer, &command, 0); return;
    }
    static bool down;                                                    // nobody stands in the level until the start screen is gone
    if (!wcsncmp(Mode(), L"TdSPTimeTrial", 13) && (down || !Pawn(pc)) && g_since > (down ? 0.1 : 1)) {
        g_since = 0; down = !down; char* client = ub::At<char*>(ub::Global<char*>(0x1FF8B20), 0x2C8);
        ub::SendKey(client + 0x3C, ub::At<void*>(client, 0x44), NameIndex(L"Enter"), down);
    }
    static double ready; ready = ub::LevelReady() ? ready + dt : 0;         // for a moment it also looks ready before the countdown
    if (ready > 0.5) { g_ready = true; ub::Log("start: ready, %ls, %d parts, level %.1f s old", Mode(), g_parts, ub::At<float>(WorldInfo(), 0xC34)); }
}
bool Early() {
    char u[400]; ub::CfgStr("Harness", "Start", "", u, sizeof u);
    if (!u[0]) {
        g_flyby = ub::CfgBool("Harness", "CheckFlyby", false);
        return g_flyby;
    }
    if (_snwprintf_s(g_url, _TRUNCATE, L"%hs", u) < 0) return false;
    if (const char* m = strstr(u, "?Game=")) { m = strchr(m, '.') ? strchr(m, '.') + 1 : m + 6; if (_snwprintf_s(g_mode, _TRUNCATE, L"%.*hs", (int)strcspn(m, "?"), m) < 0) return false; }
    return true;
}
} // namespace
namespace ub {
bool LevelReady(bool flyby) {
    char* pc = Controller(); char* wi = WorldInfo(); if (!pc || !wi || (g_url[0] && !g_sent) || (g_mode[0] && _wcsicmp(Mode(), g_mode))) return false;
    char** part = ub::At<char**>(wi, 0xBEC); const int n = ub::At<int>(wi, 0xBF0); g_parts = 0;
    for (int i = 0; i < n; ++i) if (part[i]) {
        const unsigned f = ub::At<unsigned>(part[i], 0x60); if ((f & 0x180) && !ub::At<void*>(part[i], 0x44)) return false;     // should be loaded or visible, but is not loaded
        if ((f & 0x100) && !(f & 1)) return false;                                                                               // should be visible, is not
        g_parts += f & 1;
    }
    return Pawn(pc) && (flyby || ub::At<uint8_t>(pc, 0x2FD) == 0);          // bIgnoreMoveInput until the countdown is over
}
}
UB_MODULE(start, "Start", Early, nullptr, nullptr, Tick);
