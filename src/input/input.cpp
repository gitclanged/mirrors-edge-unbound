// Button prompts follow the device last used. xinput.cpp supplies the active slot.
#include "../core/step_hooks.h"
#include <cmath>
#include <cstring>

namespace {
// ---- which device was used last
using namespace ub::viewport;
double g_mouse, g_mouseAt;
enum { Follow, Keyboard, Controller, PlayStation, Stock } g_prompts;
WORD (*padVendor)(int);
bool (*padSony)(int);
void (*showSony)(bool);
bool PadPrompts() {
    return g_prompts == Controller || g_prompts == PlayStation ||
        (g_prompts == Follow && ub::Shared().padLast && ub::Shared().active >= 0);
}
void RefreshPictures() {
    if (!showSony) return;
    const int slot = ub::Shared().active;
    const bool sony = slot >= 0 && (padSony ? padSony(slot) : (padVendor && padVendor(slot) == 0x054C));
    showSony(g_prompts == PlayStation || (g_prompts == Follow && ub::Shared().padLast && sony));
}
void SetPrompts(const char* v) {
    g_prompts = !_stricmp(v, "keyboard") ? Keyboard : !_stricmp(v, "controller") ? Controller :
                !_stricmp(v, "playstation") ? PlayStation : !_stricmp(v, "stock") ? Stock : Follow;
    RefreshPictures();
}
int __fastcall HookKey(void* self, void* edx, void* vp, int id, FName key, int ev, float amount, int pad) {
    if (ub::Blocked(pad)) return 1;
    if (!pad && ev == 0) InterlockedExchange(&ub::Shared().padLast, 0);
    return ub::Shared().originalKey(self, edx, vp, id, key, ev, amount, pad);
}
int __fastcall HookAxis(void* self, void* edx, void* vp, int id, FName key, float d, float dt, int pad) {
    if (ub::Blocked(pad)) return 1;
    if (!pad && d != 0) {                                  // a bumped mouse is not a used mouse
        double now = ub::Now();
        if (now - g_mouseAt > 0.25) g_mouse = 0;
        g_mouseAt = now; g_mouse += std::fabs(d);
        if (g_mouse > 25) InterlockedExchange(&ub::Shared().padLast, 0);
    }
    return ub::Shared().originalAxis(self, edx, vp, id, key, d, dt, pad);
}

// The online system compares "connected" flags with its last mask, stores the mask that every prompt reads and raises the change
// event that refreshes them. Show it "a pad is in use" instead of "a pad exists".
constexpr uintptr_t kJoysticks = 0x1F993C8; constexpr unsigned kStride = 0x1F0, kConnected = 0x1EC;
int* LocalControllerId() {                                 // GEngine->GamePlayers(0)->ControllerId
    char* e = ub::Global<char*>(0x1FF8B20);
    if (!e || ub::At<int>(e, 0x2C0) < 1) return nullptr;
    char* lp = **(char***)(e + 0x2BC);
    return lp ? (int*)(lp + 0x60) : nullptr;
}
using DevTick_t = void(__fastcall*)(void*, void*, float);
DevTick_t oDevTick;
void __fastcall HookDevTick(void* self, void* edx, float dt) {
    RefreshPictures();
    char* j = ub::Global<char*>(kJoysticks); int n = ub::Global<int>(kJoysticks + 4);
    if (!j || n < 4 || g_prompts == Stock) return oDevTick(self, edx, dt);
    int keep[4];
    for (int i = 0; i < 4; ++i) { int& c = *(int*)(j + i * kStride + kConnected); keep[i] = c; c = i == 0 && PadPrompts(); }
    // The player controller pauses the game when "its" pad disconnects. Keep that for a real unplug. For a switch to the keyboard
    // hide the player's controller id while the change event runs, so only the prompts react.
    static bool wasPad; bool unplugged = InterlockedExchange(&ub::Shared().unplug, 0) && wasPad; wasPad = PadPrompts();
    int* id = unplugged ? nullptr : LocalControllerId(); int real = id ? *id : 0;
    if (id) *id = 255;
    oDevTick(self, edx, dt);
    if (id) *id = real;
    for (int i = 0; i < 4; ++i) *(int*)(j + i * kStride + kConnected) = keep[i];
}

bool Early() {
    if (!ub::steps::Find("XInput")) return false;
    char v[160];
    ub::CfgStr("Input", "ButtonPrompts", ub::CfgBool("Input", "PromptsFollowDevice", true) ? "follow" : "stock", v, sizeof v); SetPrompts(v);
    bool ok = ub::viewport::Install(HookKey, HookAxis);
    ok &= ub::HookFn(0x11CECD0, (void*)HookDevTick, (void**)&oDevTick, "\x83\xEC\x0C\x53\x55\x56\x33\xD2", 8, "input device check");
    return ok;
}
void Ready() {
    padVendor = (decltype(padVendor))ub::Want("XInput.PadVendor");
    padSony = (decltype(padSony))ub::Want("XInput.PadSony");
    showSony = (decltype(showSony))ub::Want("SharpHUD.ShowSony");
    RefreshPictures();
    ub::RegisterMenuSetting("Input", "ButtonPrompts", SetPrompts);
}
} // namespace
UB_MODULE(input, "Input", Early, Ready, nullptr, nullptr);
