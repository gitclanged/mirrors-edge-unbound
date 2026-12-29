#pragma once
#include "core.h"
#include <cstring>

// Installed once at startup. Only the optional fixed-step mode changes
// the selection, on the game thread between engine calls.
namespace ub::steps {
Module* Find(const char* name);
void Installing(const char* name);
bool Recording();
// Both scripts run from PostRender and still need fractional progress.
inline bool DrawsHUD(const char* path) {
    return !strcmp(path,"TdGame.TdTimeTrialHUD.DrawTrackProgress") ||
           !strcmp(path,"TdGame.TdTimeTrialHUD.DrawStarRating");
}
void Remember(uintptr_t at, const void* before, size_t size, bool detour);
bool Stock(bool enable);
void StockScripts(bool enable);
}
