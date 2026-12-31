#pragma once
#include "../core/script.h"

// The menu and the race can both run on a standalone world while signed in.
// Require the connection's disconnected state AND both native queries.
namespace ub {
struct OfflineBoards {
    void *system{}, *connection{}, *disconnected{};
    bool Resolve() {
        system = FindObject("Class","Tp.TpSystem");
        connection = FindObject("Class","Tp.TpFeslConnection");
        disconnected = FindObject("State","Tp.TpSystem.__Disconnected");
        auto game = FindObject("Class","TdGame.TdGameInfo");
        auto world = FindObject("Class","Engine.WorldInfo");
        return system && connection && disconnected && game && world &&
            FieldOffset(system,"Connection") == 0xD0 && FieldOffset(game,"OnlineSub") == 0x308 &&
            FieldOffset(game,"bOnlineMode") == 0x33C && FieldOffset(game,"WorldInfo") == 0x9C &&
            FieldOffset(world,"NetMode") == 0xC9C && FieldOffset(world,"Game") == 0xCC4 &&
            Same(0x11DACD0,"\xF6\x41\x40\x01\x75\x3B\x83\xB9",8,"board login query") &&
            Same(0x11DAD30,"\xB8\x01\x00\x00\x00\x84\x41\x40",8,"board connection query");
    }
    bool Offline(void* game) const {
        auto info = game ? At<void*>(game,0x9C) : nullptr;
        if (!info || At<void*>(info,0xCC4) != game || At<unsigned char>(info,0xC9C) ||
            (At<unsigned>(game,0x33C) & 8)) return false;
        auto sys = At<void*>(game,0x308);
        if (!sys || ClassOf(sys) != system) return false;
        auto state = At<void*>(sys,0x18), c = At<void*>(sys,0xD0);
        if (!state || At<void*>(state,0x1C) != disconnected || !c || ClassOf(c) != connection ||
            At<void*>(c,0x3C) != sys || VT(c,0x160) != 0x11DACD0 || VT(c,0x164) != 0x11DAD30) return false;
        using Query = int(__thiscall*)(void*);
        return !((Query)VT(c,0x160))(c) && !((Query)VT(c,0x164))(c);
    }
};

// One owner for the two main-menu actions, even with both options enabled.
// Keep the game's user-selection path when the player chose OfflineTrials.
namespace races {
inline OfflineBoards boards;
inline void* menuGame;
inline ScriptHandler skipLogin, openLevel, openTrial;
inline bool extraButton, levelHook, trialHook;
inline bool ResolveMenu() {
    if (!menuGame && boards.Resolve()) menuGame = FindObject("Class","TdGame.TdMenuGameInfo");
    return menuGame != nullptr;
}
inline void* OfflineMenu() {
    if (!menuGame) return nullptr;
    auto world = Global<void*>(0x1FFBCA4);
    auto level = world ? At<void*>(world,0x50) : nullptr;
    auto actors = level && At<int>(level,0x40) > 0 ? At<void**>(level,0x3C) : nullptr;
    auto game = actors && *actors ? At<void*>(*actors,0xCC4) : nullptr;
    return game && ClassOf(game) == menuGame && boards.Offline(game) ? game : nullptr;
}
inline void Dispatch(ScriptCall& c, bool level, bool offline) {
    if (offline) {
        if (skipLogin) return skipLogin(c);
        if (auto open = level ? openLevel : openTrial) return open(c);
    }
    // Never send a borrowed speedrun button to a connected board.
    if (!level || !extraButton) c.original();
}
inline void Level(ScriptCall& c) { Dispatch(c,true,OfflineMenu()); }
inline void Trial(ScriptCall& c) { Dispatch(c,false,OfflineMenu()); }
inline bool Install() {
    if (levelHook && trialHook) return true;
    if (!ResolveMenu()) return false;
    if (!levelHook) levelHook = HookScript("TdGame.TdUIScene_MainMenu.OnLevelRace",Level);
    if (!trialHook) trialHook = HookScript("TdGame.TdUIScene_MainMenu.OnTimeTrialRace",Trial);
    return levelHook && trialHook;
}
}
}
