// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#include "../src/ui/offline_trials.cpp"

namespace {
BYTE menu[0x440], login[0x16C], fn[0xB0], beginFn[0xB0], userFn[0xB0];
int callbacks, questions, registrations, required;
bool enabled, conflict;
ub::ScriptHandler open[2], beginHook, userHook;
void __fastcall Played(void* self, void*, void* event, void*, void*) {
    CHECK(self == login && event == fn && ub::At<int>(login, 0x84) == 7);
    CHECK(current && !current->pending);
    ++callbacks;
}
}
namespace ub {
bool CfgBool(const char*, const char*, bool def) { CHECK(!def); return enabled; }
void* FindObject(const char*, const char* path) {
    if (!strcmp(path, callback)) return fn;
    if (!strcmp(path, start)) return beginFn;
    if (!strcmp(path, setUser)) return userFn;
    return strstr(path,"MainMenu") ? menu : login;
}
int FieldOffset(void*, const char* name) {
    if (!strcmp(name,"Connection")) return 0xD0;
    if (!strcmp(name,"OnlineSub")) return 0x308;
    if (!strcmp(name,"bOnlineMode")) return 0x33C;
    if (!strcmp(name,"WorldInfo")) return 0x9C;
    if (!strcmp(name,"NetMode")) return 0xC9C;
    if (!strcmp(name,"Game")) return 0xCC4;
    if (!strcmp(name,"LoginHandler")) return 0x380;
    if (!strcmp(name,"__OnPlayOffline__Delegate")) return 0x13C;
    if (!strcmp(name,"LocalUserNum")) return 0x84;
    return 0;
}
bool HookScript(const char* path, ScriptHandler h) {
    ++registrations;
    if (!strcmp(path, setUser)) { if (conflict) return false; userHook = h; }
    else if (!strcmp(path, start)) beginHook = h;
    else open[strstr(path, "OnLevelRace") != nullptr] = h;
    return true;
}
void ScriptCall::original() {
    CHECK(!done);
    done = true;
    if (self == menu) {
        At<int>(login, 0x84) = -1;
        Frame frame{};
        frame.locals = (BYTE*)&required;
        ScriptCall begin{login, frame, nullptr, false};
        beginHook(begin);
        ScriptCall set{login, frame, nullptr, false, 1};
        userHook(set);
        CHECK(set.done);
    } else if (hook == 1) field<int>(0x84) = 7;
    else ++questions;
}
}
int main() {
    game::Load();
    Ready(); CHECK(!registrations);
    enabled = true;
    ub::At<void*>(menu, 0x380) = login;
    ub::At<void*>(login, 0x13C) = menu;
    ub::At<uintptr_t>(login, 0) = 0x1CCAE98;
    ub::At<uintptr_t>(fn, 0xAC) = 0x1148D50;
    ub::At<void*>(fn, 0x54) = fn;
    ub::At<WORD>(beginFn, 0xA2) = ub::At<WORD>(userFn, 0xA2) = 4;
    conflict = true;
    Ready(); CHECK(registrations == 1 && !beginHook);
    conflict = false;
    Ready(); CHECK(registrations == 5 && open[0] && open[1]);
    game::Jump(processEvent, (void*)Played);
    ub::Frame f{};
    f.locals = (BYTE*)&required;
    CHECK(ub::races::Install() && registrations == 5);
    ub::races::openTrial = ub::races::openLevel = [](ub::ScriptCall&){ CHECK(false); };
    for (bool level : {false,true}) {
        ub::ScriptCall call{menu, f, nullptr, false};
        ub::races::Dispatch(call, level, true);
        CHECK(!current);
    }
    CHECK(callbacks == 2 && !questions);
    required = 1;
    ub::ScriptCall online{menu, f, nullptr, false};
    ub::races::Dispatch(online, false, true);
    required = 0;
    ub::ScriptCall unrelated{login, f, nullptr, false};
    beginHook(unrelated);
    ub::At<void*>(login, 0x13C) = nullptr;
    ub::ScriptCall missing{menu, f, nullptr, false};
    ub::races::Dispatch(missing, true, true);
    CHECK(callbacks == 2 && questions == 3);
    ub::ScriptCall connected{menu, f, nullptr, false};
    ub::races::Dispatch(connected, false, false);
    CHECK(connected.done && questions == 4);
    ub::races::extraButton = true;
    ub::ScriptCall protectedButton{menu, f, nullptr, false};
    ub::races::Dispatch(protectedButton, true, false);
    CHECK(!protectedButton.done && callbacks == 2);
    puts("OfflineTrials: both actions complete after setting user, other requests unchanged");
}
