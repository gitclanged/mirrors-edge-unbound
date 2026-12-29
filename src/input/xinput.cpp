// Controller polling and the active slot. Device prompts live in input.cpp.
//
// Stock game: polls XInput slots 0-3 on the game thread every frame, and only slot 0 can drive the player. Empty slots are slow
// to poll. Prompts show pad buttons whenever any pad sits in slot 0, whatever the player is really using. An analog keyboard
// that also presents itself as a pad (Wooting) takes slot 0, so a real pad is ignored and prompts are always pad buttons.
//
// Here: a background thread watches all slots. The pad that was used last drives the player, whichever slot it is in. Prompts follow the
// device used last, and a keyboard's own analog sticks count as the keyboard.
#include "../core/core.h"
#include <cstdlib>
#include <cstring>

namespace {
struct Pad { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
struct State { DWORD packet; Pad pad; };
struct Vib { WORD l, r; };
struct CapsEx { BYTE type, subType; WORD flags; Pad pad; Vib vib; WORD vid, pid, version, unk1; DWORD unk2; };

using GetState_t = DWORD(WINAPI*)(DWORD, State*);
using SetState_t = DWORD(WINAPI*)(DWORD, Vib*);
using CapsEx_t = DWORD(WINAPI*)(DWORD, DWORD, DWORD, CapsEx*);
GetState_t xGet, originalGet; SetState_t xSet, originalSet; CapsEx_t xCaps;

struct Slot { bool connected, keyboard; WORD vid, pid; State st; Pad reference; uint64_t order; double probeAt; };
SRWLOCK g_lock = SRWLOCK_INIT;
Slot g_slot[4];                         // guarded by g_lock
volatile LONG g_running = 0;
unsigned g_initialRumble;              // raw slots started before takeover, guarded by g_lock
uint64_t g_order;                      // polling thread only, distinct even at equal timestamps
WORD g_kbVid[16]; int g_kbVids;

// Record meaningful movement, including slow travel over many polls. Rearm at the dead zone.
int InUse(const Pad& a, Pad& was) {
    auto trigger = [](BYTE x, BYTE& prev) {
        if (x <= 40) { prev = x; return false; }
        return prev <= 40 || abs(x - prev) >= 4;
    };
    auto stick = [](SHORT x, SHORT y, SHORT& px, SHORT& py) {
        auto outside = [](SHORT u, SHORT v) { return double(u)*u + double(v)*v > 9000.0 * 9000.0; };
        if (!outside(x, y)) { px = x; py = y; return false; }
        return !outside(px, py) || abs(x - px) >= 768 || abs(y - py) >= 768;
    };
    const bool press = (a.buttons & ~was.buttons) != 0;
    // All slots rearm on release. Only the winner commits a new press or
    // movement, so a held control that lost this poll can still win the next.
    was.buttons &= a.buttons;
    const bool left = trigger(a.lt, was.lt), right = trigger(a.rt, was.rt);
    const bool move = stick(a.lx, a.ly, was.lx, was.ly), look = stick(a.rx, a.ry, was.rx, was.ry);
    return press ? 2 : int(left || right || move || look);
}

void Identify(DWORD i, Slot& s) {
    CapsEx c{}; s.vid = s.pid = 0;
    if (xCaps && !(ub::Shared().testPad && i == 1) && xCaps(1, i, 0, &c) == ERROR_SUCCESS) { s.vid = c.vid; s.pid = c.pid; }
    s.keyboard = false;
    for (int k = 0; k < g_kbVids; ++k) if (s.vid && s.vid == g_kbVid[k]) s.keyboard = true;
    ub::Log("pad in slot %lu: %04X:%04X%s", i, s.vid, s.pid, s.keyboard ? " (analog keyboard)" : "");
}

DWORD WINAPI Poll(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    bool first = true;
    do {
        double now = ub::Now();
        const LONG previous = ub::Shared().active;
        int activity[4]{};
        bool unplugged = false;
        for (DWORD i = 0; i < 4; ++i) {
            Slot s; AcquireSRWLockShared(&g_lock); s = g_slot[i]; ReleaseSRWLockShared(&g_lock);
            if (!s.connected && now < s.probeAt) continue;
            State st{}; bool ok = ub::Shared().testPad && i == 1 ? ub::Shared().testPad(&st) : xGet(i, &st) == ERROR_SUCCESS;
            if (!ok) {
                if (s.connected) {
                    ub::Log("pad in slot %lu disconnected", i);
                    if (!s.keyboard && LONG(i) == previous) unplugged = true;
                }
                s.connected = false; s.st = State{};
                s.probeAt = now + 1.5 + 0.25 * i;      // empty slots are slow to ask, so ask rarely and never all at once
            } else {
                if (!s.connected) { Identify(i, s); s.order = 0; s.reference = st.pad; }
                else activity[i] = InUse(st.pad, s.reference);
                s.connected = true; s.st = st;
            }
            AcquireSRWLockExclusive(&g_lock); g_slot[i] = s; ReleaseSRWLockExclusive(&g_lock);
        }
        // Real pads win simultaneous use. Within each class, prefer a
        // button to motion, then the most recent winner, then slot order.
        int best = -1, strongest = 0;
        AcquireSRWLockExclusive(&g_lock);
        for (int i = 0; i < 4; ++i) if (g_slot[i].connected) {
            auto& slot = g_slot[i];
            const int rank = activity[i] ? activity[i] + 2 * !slot.keyboard : 0;
            if (best < 0 || rank > strongest || (rank == strongest &&
                (slot.order > g_slot[best].order ||
                 (slot.order == g_slot[best].order && !slot.keyboard && g_slot[best].keyboard)))) {
                strongest = rank; best = i;
            }
        }
        if (unplugged) InterlockedExchange(&ub::Shared().unplug, 1);
        if (strongest) {
            g_slot[best].order = ++g_order;
            g_slot[best].reference = g_slot[best].st.pad;
        }
        if (strongest || unplugged || (best >= 0 && best != previous && g_slot[best].keyboard))
            InterlockedExchange(&ub::Shared().padLast, strongest && !g_slot[best].keyboard);
        LONG old = InterlockedExchange(&ub::Shared().active, best);
        unsigned stop = 0;
        if (first) {
            stop = g_initialRumble;
            g_initialRumble = 0;
            if (best >= 0 && !g_slot[best].keyboard) stop &= ~(1u << best);
            InterlockedExchange(&g_running, 1);
            first = false;
        }
        ReleaseSRWLockExclusive(&g_lock);
        if (old >= 0 && old != best) { Vib off{}; xSet(old, &off); }            // the game's "stop" would go to the new pad, and this one would rumble on
        if (stop) for (DWORD i = 0; i < 4; ++i) if (stop & (1u << i)) {
            Vib off{}; originalSet(i, &off);
        }
        Sleep(1);
    } while (g_running);
    return 0;
}

// The game's only XInputGetState call. Its slot 0 is the player. A connected pad answers in 2.4 us (empty slots take 84), so it is asked at this very
// moment. What the thread saw last can be 1 ms old, and is the answer only if the pad has just gone away.
DWORD WINAPI GameGetState(DWORD index, State* out) {
    if (!g_running) return originalGet(index, out);
    LONG a = ub::Shared().active;
    if (index != 0 || a < 0) return ERROR_DEVICE_NOT_CONNECTED;
    if (!(ub::Shared().testPad && a == 1) && xGet(a, out) == ERROR_SUCCESS) return ERROR_SUCCESS;
    AcquireSRWLockShared(&g_lock);
    bool ok = g_slot[a].connected; *out = g_slot[a].st;
    ReleaseSRWLockShared(&g_lock);
    return ok ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI GameSetState(DWORD index, Vib* v) {
    if (!g_running) {
        // The first poll can finish during the driver call. Publish the raw
        // slot under the takeover lock or stop it ourselves if routing changed.
        const DWORD result = originalSet(index, v);
        if (result != ERROR_SUCCESS || index >= 4 || !v) return result;
        const bool on = v->l || v->r;
        AcquireSRWLockExclusive(&g_lock);
        const bool stop = g_running && on && (LONG(index) != ub::Shared().active || g_slot[index].keyboard);
        if (!g_running) {
            if (on) g_initialRumble |= 1u << index;
            else g_initialRumble &= ~(1u << index);
        }
        ReleaseSRWLockExclusive(&g_lock);
        if (stop) { Vib off{}; originalSet(index, &off); }
        return result;
    }
    AcquireSRWLockShared(&g_lock);
    const LONG a = ub::Shared().active;
    const bool send = index == 0 && a >= 0 && g_slot[a].connected && !g_slot[a].keyboard;
    ReleaseSRWLockShared(&g_lock);
    if (!send) return ERROR_SUCCESS;
    const DWORD result = xSet(a, v);
    if (a != ub::Shared().active) { Vib off{}; xSet(a, &off); }
    return result;
}

bool Early() {
    char v[160]; ub::CfgStr("Input", "AnalogKeyboards", "31E3", v, sizeof v);
    for (char* c = strtok(v, ", "); c && g_kbVids < 16; c = strtok(nullptr, ", ")) g_kbVid[g_kbVids++] = (WORD)strtoul(c, nullptr, 16);
    HMODULE x = GetModuleHandleA("xinput1_3.dll");           // already loaded: the game imports it
    if (!x) return false;
    xGet = (GetState_t)GetProcAddress(x, "XInputGetState"); xSet = (SetState_t)GetProcAddress(x, "XInputSetState");
    if (!xGet || !xSet) return false;
    bool ok = ub::HookImport("XINPUT1_3.dll", (const char*)2, (void*)GameGetState, (void**)&originalGet)
           && ub::HookImport("XINPUT1_3.dll", (const char*)3, (void*)GameSetState, (void**)&originalSet);
    return ok;
}
void Ready() {
    if (HMODULE x4 = LoadLibraryA("xinput1_4.dll")) {         // the newer library also reports which device it is
        auto g = (GetState_t)GetProcAddress(x4, "XInputGetState"); auto s = (SetState_t)GetProcAddress(x4, "XInputSetState");
        if (g && s) { xGet = g; xSet = s; xCaps = (CapsEx_t)GetProcAddress(x4, (LPCSTR)108); }
    }
    if (HANDLE t = CreateThread(nullptr, 0, Poll, nullptr, 0, nullptr)) CloseHandle(t);
    else ub::Log("XInput: polling thread unavailable, keeping original controller calls");
}
} // namespace
UB_MODULE(xinput, "XInput", Early, Ready, nullptr, nullptr);
