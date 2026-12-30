// Lend the script its setting only for the call that reads it. Never edit
// defaults, configuration files, clock rates or the running race timer.
#include "offline.h"
#include "../core/step_hooks.h"
#include <cstring>

namespace {
ub::OfflineBoards boards;
int countdown = 3;
bool installed, fixed;
int Count(const char* value) { return !strcmp(value,"1") ? 1 : !strcmp(value,"2") ? 2 : 3; }

void Begin(ub::ScriptCall& c) {
    // Engine62 redirects the world call on a live switch. Fail closed on
    // any other redirect too, including a change since entering the menu.
    if (countdown == 3 || fixed || memcmp((void*)0xECD737,"\xE8\xF4\xE0\xC8\xFF",5) ||
        !boards.Offline(c.self)) return c.original();
    int& seconds = c.field<int>(0x3B8);
    if (seconds != 3) {
        static bool reported;
        if (!reported) ub::Log("SKIP Countdown: unexpected original %d",seconds);
        reported = true;
        return c.original();
    }
    seconds = countdown;
    c.original(); // RaceCountDown.BeginState adds one to this number
    seconds = 3;
#ifndef UB_RELEASE
    ub::Log("Countdown: %d, timer %d",countdown,c.field<int>(0x3BC));
#endif
}

void SetCount(const char* value) {
    countdown = Count(value);
    if (installed || countdown == 3) return;
    auto game = ub::FindObject("Class","TdGame.TdSPTimeTrialGame");
    installed = game && ub::FieldOffset(game,"RaceCountDownTime") == 0x3B8 &&
        ub::FieldOffset(game,"RaceCountDownTimer") == 0x3BC && boards.Resolve() &&
        ub::HookScript("TdGame.TdSPTimeTrialGame.RaceCountDown.BeginState",Begin);
    if (!installed) ub::Log("SKIP Countdown: unknown race or connection layout");
}
void Ready() {
    char value[16];
    ub::CfgStr("Rate","EngineRate","0",value,sizeof value);
    fixed = !ub::steps::Find("Engine62") && !strcmp(value,"62");
    ub::RegisterMenuSetting("Startup","Countdown",SetCount);
    ub::CfgStr("Startup","Countdown","3",value,sizeof value);
    SetCount(value);
}
}
UB_MODULE(countdownModule, "Countdown", nullptr, Ready, nullptr, nullptr);
