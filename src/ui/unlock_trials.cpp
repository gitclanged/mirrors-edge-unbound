// Answer only the offline menu's questions. Never set a profile field, even
// temporarily. Result processing and achievements see the real answers.
#include "offline.h"

namespace {
using ub::At;
using ub::races::extraButton;
void *openSpeedrun, *openTrial;
enum Scope { None, Main, Trials } scope;
bool enabled;

void WithMenu(ub::ScriptCall& c, Scope which) {
    Scope saved = scope;
    scope = enabled && ub::races::OfflineMenu() ? which : None;
    c.original();
    scope = saved;
}
void MainMenu(ub::ScriptCall& c) {
    extraButton = false;
    WithMenu(c,Main);
}
void TrialMenu(ub::ScriptCall& c) {
    WithMenu(c,(c.field<unsigned>(0x1E4) & 0x80000) ? None : Trials); // bRequiresOnlineService
}
void Levels(ub::ScriptCall& c) {
    c.original();
    if (scope == Main && c.result && !*(int*)c.result) {
        extraButton = true;
        *(int*)c.result = 1;
#ifndef UB_RELEASE
        ub::Log("UnlockTrials: offline speedrun button added");
#endif
    }
}
void Stretch(ub::ScriptCall& c) {
    c.original();
    if (scope == Trials && c.result && c.local<int>(0) >= 1 && c.local<int>(0) <= 24) {
#ifndef UB_RELEASE
        if (!*(int*)c.result) ub::Log("UnlockTrials: originally locked stretch %d",c.local<int>(0));
#endif
        *(int*)c.result = 1;
    }
}
void Open(ub::ScriptCall& c, void* callback) {
    if (ub::VT(c.self,0xF4) != 0x114AB80) return;
    unsigned animation = 0;
    using Process = void(__thiscall*)(void*,void*,void*,void*);
    ((Process)ub::VT(c.self,0xF4))(c.self,callback,&animation,nullptr);
}
void Speedrun(ub::ScriptCall& c) { Open(c,openSpeedrun); }
void TimeTrial(ub::ScriptCall& c) { Open(c,openTrial); }
bool Callback(void* f) {
    return f && At<uintptr_t>(f,0xAC) == 0x1148D50 && !At<WORD>(f,0x94) &&
        ub::FieldOffset(f,"SceneAnim") == 0 && At<WORD>(f,0xA2) > 0 && At<WORD>(f,0xA2) <= 4;
}
bool Install() {
    openSpeedrun = ub::FindObject("Function","TdGame.TdUIScene_MainMenu.OpenLevelRaceOfflineSceneCallback");
    openTrial = ub::FindObject("Function","TdGame.TdUIScene_MainMenu.OpenTimeTrialOfflineSceneCallback");
    auto scene = ub::FindObject("Class","TdGame.TdUIScene_TimeTrial");
    auto stretch = ub::FindObject("Function","TdGame.TdProfileSettings.IsTTStretchUnlocked");
    return scene && ub::FieldOffset(scene,"bRequiresOnlineService") == 0x1E4 &&
        stretch && ub::FieldOffset(stretch,"StretchIndex") == 0 &&
        Callback(openSpeedrun) && Callback(openTrial) &&
        ub::Same(0x114AB80,"\x55\x8B\xEC\x6A\xFF\x68\x58\xD6\x9C\x01",10,"speedrun menu event") &&
        ub::races::Install() &&
        ub::HookScript("TdGame.TdUIScene_MainMenu.InitializeWidgetsData",MainMenu) &&
        ub::HookScript("TdGame.TdUIScene_TimeTrial.PostInitialize",TrialMenu) &&
        ub::HookScript("TdGame.TdUIScene_TimeTrial.OnReadTimesCompleteDelegate",TrialMenu) &&
        ub::HookScript("TdGame.TdUIScene_TimeTrial.StretchList_OnSubmitSelection",TrialMenu) &&
        ub::HookScript("TdGame.TdProfileSettings.IsAllLevelsUnlocked",Levels) &&
        ub::HookScript("TdGame.TdProfileSettings.IsTTStretchUnlocked",Stretch);
}
void Ready() {
    if (!ub::CfgBool("Startup","UnlockTrials",false)) return;
    enabled = Install();
    if (enabled) {
        ub::races::openLevel = Speedrun;
        ub::races::openTrial = TimeTrial;
    }
    ub::Log(enabled ? "UnlockTrials: offline menu only" : "SKIP UnlockTrials: unknown menu or connection layout");
}
}
UB_MODULE(unlockTrials, "UnlockTrials", nullptr, Ready, nullptr, nullptr);
