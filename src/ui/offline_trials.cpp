// Only the two main menu race actions. Their delegates and local player selection
// stay in script, as do the scene transitions, times, stars and ghosts.
#include "offline.h"
#include <cstring>

namespace {
constexpr char start[] = "TdGame.TdOnlineLoginHandler.StartConnection";
constexpr char setUser[] = "TdGame.TdOnlineLoginHandler.SetLocalUserNum";
constexpr char callback[] = "TdGame.TdOnlineLoginHandler.PlayOfflineCallback";
constexpr uintptr_t processEvent = 0x114AB80;
void* playOffline;

struct Race {
    void* menu;
    void* handler;
    bool pending;
};
Race* current;   // The menu calls both functions synchronously on the game thread.

void RaceMenu(ub::ScriptCall& c) {
    Race race{c.self, c.field<void*>(0x380), false};
    Race* previous = current;
    current = &race;
    c.original();
    current = previous;
}

bool CanPlayOffline(void* self, void* delegateOwner, int required) {
    return current && current->handler == self && current->menu == delegateOwner &&
           !required && ub::VT(self, 0xF4) == processEvent &&
           ub::At<uintptr_t>(playOffline, 0xAC) == 0x1148D50;
}

void StartConnection(ub::ScriptCall& c) {
    if (CanPlayOffline(c.self, c.field<void*>(0x13C), c.local<int>(0))) {
        current->pending = true;
        return;
    }
    c.original();
}

void SetUser(ub::ScriptCall& c) {
    c.original();
    if (!current || !current->pending || current->handler != c.self) return;
    current->pending = false;
    ub::Log("OfflineTrials: PlayOfflineCallback after SetLocalUserNum (%d)", c.field<int>(0x84));
    using Process = void(__thiscall*)(void*, void*, void*, void*);
    unsigned params{};
    ((Process)processEvent)(c.self, playOffline, &params, nullptr);
}

// Custom maps need the same offline check even when the player keeps
// the connection question. Installing the race hooks stays optional.
bool Early() {
    return ub::Offer("Offline.MenuGame",(void*)ub::races::OfflineMenu);
}
void Ready() {
    if (!ub::races::ResolveMenu()) {
        ub::Log("SKIP offline menu: unknown menu or connection layout");
        return;
    }
    if (!ub::CfgBool("Startup", "OfflineTrials", false)) return;
    void* menu = ub::FindObject("Class", "TdGame.TdUIScene_MainMenu");
    void* handler = ub::FindObject("Class", "TdGame.TdOnlineLoginHandler");
    void* begin = ub::FindObject("Function", start);
    void* user = ub::FindObject("Function", setUser);
    playOffline = ub::FindObject("Function", callback);
    if (!menu || !handler || !begin || !user || !playOffline ||
        ub::FieldOffset(menu, "LoginHandler") != 0x380 ||
        ub::FieldOffset(handler, "__OnPlayOffline__Delegate") != 0x13C ||
        ub::FieldOffset(handler, "LocalUserNum") != 0x84 ||
        ub::FieldOffset(begin, "IsConnectionRequired") != 0 || ub::At<WORD>(begin, 0xA2) != 4 ||
        ub::FieldOffset(user, "Value") != 0 || ub::At<WORD>(user, 0xA2) != 4 ||
        ub::At<WORD>(playOffline, 0xA2) || ub::At<uintptr_t>(playOffline, 0xAC) != 0x1148D50 ||
        !ub::At<void*>(playOffline, 0x54) || memcmp((void*)processEvent, "\x55\x8B\xEC\x6A\xFF\x68\x58\xD6\x9C\x01", 10)) {
        ub::Log("SKIP OfflineTrials: incompatible menu, login handler or ProcessEvent");
        return;
    }
    // Never suppress the question without the corresponding completion hook.
    if (!ub::HookScript(setUser, SetUser) || !ub::HookScript(start, StartConnection)) return;
    if (ub::races::Install()) ub::races::skipLogin = RaceMenu;
    else ub::Log("SKIP OfflineTrials: unknown menu or connection layout");
}
}
UB_MODULE(offlineTrials, "OfflineTrials", Early, Ready, nullptr, nullptr);
