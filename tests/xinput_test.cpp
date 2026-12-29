// A polling pass and the game's calls, with four synthetic devices and no thread.
#include "../src/core/core.h"
#include <cstdio>
#include <initializer_list>
#include <cstring>
static void Stop(DWORD);
static FARPROC WINAPI Export(HMODULE, LPCSTR);
#define Sleep Stop
#define GetModuleHandleA(x) ((HMODULE)1)
#define GetProcAddress Export
#define LoadLibraryA(x) ((HMODULE)0)
#define CreateThread(...) ((HANDLE)0)
#include "../src/input/xinput.cpp"
#undef CreateThread
#undef LoadLibraryA
#undef GetModuleHandleA
#undef GetProcAddress
#undef Sleep

static int fails, refuse;
#define CHECK(x) do { if (!(x)) { ++fails; printf("FAIL %d %s\n", __LINE__, #x); } } while (0)
static State states[4];
static bool connected[] = {true, true, true, false};
static bool switchDuringRumble, finishPollDuringRumble;
static int keyboard = 0;
static void Pass();
static WORD vibrate[4];
static DWORD WINAPI Get(DWORD i, State* s) { *s = states[i]; return connected[i] ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED; }
static DWORD WINAPI Set(DWORD i, Vib* v) {
    if (switchDuringRumble && v->l) InterlockedExchange(&ub::Shared().active, 0);
    if (finishPollDuringRumble && v->l) { finishPollDuringRumble = false; Pass(); }
    vibrate[i] = v->l | v->r; return ERROR_SUCCESS;
}
static FARPROC WINAPI Export(HMODULE, LPCSTR n) { return !strcmp(n,"XInputGetState") ? (FARPROC)Get : (FARPROC)Set; }
static DWORD WINAPI Caps(DWORD, DWORD i, DWORD, CapsEx* c) { c->vid = int(i) == keyboard ? 0x31e3 : 1; return ERROR_SUCCESS; }
namespace ub {
// Every action in the matrix occurs within the same clock sample.
double Now() { return 7.; }
bool HookImport(const char*, const char* n, void*, void** old, HMODULE) {
    if (int(n) == refuse) return false;
    if (old) *old = int(n) == 2 ? (void*)Get : (void*)Set;
    return true;
}
}
static void Stop(DWORD) { g_running = 0; }
static void Pass() { Poll(nullptr); g_running = 1; }
static void Reset(int keys) {
    keyboard = keys;
    switchDuringRumble = false;
    g_running = 0;
    for (int i = 0; i < 4; ++i) {
        connected[i] = true; states[i] = {}; g_slot[i] = {}; vibrate[i] = 0;
    }
    auto& shared = ub::Shared();
    shared.active = -1; shared.padLast = shared.unplug = 0;
}
static void Press(Pad& pad, int kind) {
    if (kind == 0) pad.buttons = 1;
    if (kind == 1) pad.lx = 25000;
    if (kind == 2) pad.lt = 130;
}
static void Matrix() {
    auto& shared = ub::Shared();
    for (int first : {0,1}) {
        const int second = 1-first;
        Reset(second);
        Vib start{23,0};
        for (int i = 0; i < 4; ++i) CHECK(GameSetState(i,&start) == ERROR_SUCCESS);
        Pass();
        CHECK(shared.active == first);
        for (int i = 0; i < 4; ++i) CHECK(vibrate[i] == (i == first ? 23 : 0));
        Reset(second);
        for (int i = 0; i < 4; ++i) connected[i] = i == second;
        Vib right{0,42};
        CHECK(GameSetState(second,&right) == ERROR_SUCCESS);
        Pass(); CHECK(shared.active == second && !vibrate[second]);
        Reset(second);
        finishPollDuringRumble = true;
        CHECK(GameSetState(second,&start) == ERROR_SUCCESS && !vibrate[second]);
        // Same poll and same timestamp. Exercise both slot orders, every
        // input pair, and both possible previous winners (or neither).
        for (int keys : {-1,second}) for (int last : {-1,0,1})
        for (int a : {0,1,2}) for (int b : {0,1,2}) {
            Reset(keys); Pass();
            if (last >= 0) {
                states[last].pad.buttons = 8;
                Pass(); CHECK(shared.active == last);
                states[last].pad = {}; Pass();
            }
            Press(states[first].pad,a);
            Press(states[second].pad,b);
            const int tie = last < 0 ? 0 : last;
            // Pad beats keyboard, then button beats motion, then recency.
            const int winner = keys >= 0 ? first : !a && b ? first : a && !b ? second : tie;
            const int loser = 1-winner;
            Pass(); CHECK(shared.active == winner && bool(shared.padLast) == (winner != keys));
            Pass(); CHECK(shared.active == loser && bool(shared.padLast) == (loser != keys));
            Pass(); CHECK(shared.active == loser); // no flip back on an equal timestamp
            states[winner].pad.ry = 22000;
            Pass(); CHECK(shared.active == winner && bool(shared.padLast) == (winner != keys));
            Pass(); CHECK(shared.active == winner); // old deflection was already used
        }
        for (int keys : {-1,second}) {
            Reset(keys); Pass();
            auto& other = states[second].pad;
            states[first].pad.buttons = 16;
            Pass(); CHECK(shared.active == first);
            // Releasing a losing control before it wins cancels it.
            states[first].pad.buttons = 32;
            other.buttons = 4; other.rx = 30000;
            Pass(); CHECK(shared.active == first);
            other = {}; Pass(); CHECK(shared.active == first);
            other.buttons = 4; Pass(); CHECK(shared.active == second);
            // Re-arm the button even when the same pad loses a stick change.
            other.buttons = 0; other.rx = 30000; states[first].pad.buttons = 64;
            Pass(); CHECK(shared.active == first);
            other.rx = 0; other.buttons = 4; Pass(); CHECK(shared.active == second);
        }
        Reset(second); Pass();
        states[second].pad.buttons = 1;
        states[first].pad.lt = 80;
        Pass(); CHECK(shared.active == first && shared.padLast);
        states[first].pad.lt = 90; Pass(); CHECK(shared.active == first);
        Pass(); CHECK(shared.active == second && !shared.padLast);
    }
}
int main() {
    State s{}; Vib v{17,0};
    for (int site : {2, 3, 0}) {
        refuse = site;
        CHECK(Early() == (refuse == 0));
        if (!refuse) Ready(); // thread creation refused
        if (refuse != 2) CHECK(GameGetState(1, &s) == ERROR_SUCCESS);
        if (!refuse) CHECK(GameSetState(2, &v) == ERROR_SUCCESS && vibrate[2] == 17);
    }
    xCaps = Caps;
    auto& shared = ub::Shared();
    states[0].pad.lx = 12000; Pass();
    states[1].pad.buttons = 1; Pass();
    CHECK(shared.active == 1 && shared.padLast && !GameGetState(0, &s) && s.pad.buttons == 1);
    connected[2] = false; Pass();
    CHECK(shared.active == 1 && shared.padLast && !shared.unplug);
    shared.unplug = 0;
    states[0].pad.lx += 50; Pass(); CHECK(shared.active == 1);
    for (int i = 0; i < 10; ++i) { states[0].pad.lx += 100; Pass(); }
    CHECK(shared.active == 0 && !shared.padLast);
    states[0].pad.buttons = states[1].pad.buttons = 2; Pass();
    CHECK(shared.active == 1 && shared.padLast);
    states[0].pad.lt = 60; Pass(); CHECK(!shared.padLast && shared.active == 0);
    states[1].pad.rt = 60; Pass(); CHECK(shared.padLast && shared.active == 1);
    switchDuringRumble = true;
    GameSetState(0, &v); CHECK(!vibrate[1]);
    shared.active = 1; connected[1] = false; Pass();
    CHECK(shared.unplug && !shared.padLast && shared.active == 0);
    Matrix();
    printf("controller failures %d\n", fails);
    return fails != 0;
}
