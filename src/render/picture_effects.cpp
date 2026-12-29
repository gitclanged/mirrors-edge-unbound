// Three effects of the game that not everybody likes, each with its own switch. 1 = as the game has it.
// The game's own switches in TdEngine.ini stay untouched: they need a restart, and depth blur there takes the bloom along.
//   MotionBlur    TdMotionBlurPostProcess.IsShown (12CBC00) answers no, as with TdMotionBlur=False.
//   DepthOfField  The depth blur and bloom effect is built at FDB525. In scenes without depth blur the game itself sets the near and far
//                 amounts to 0 there (FDB47F) and keeps the bloom. Do the same everywhere.
//   SpeedLines    TdHudEffectManager.UpdateStreakEffect is left out. Streaks on the screen at that moment end by their own life span.
#include "../core/script.h"

namespace {
bool blur, depth, lines, hasBlur, hasDepth;
int(__thiscall* shown)(void*, void* view);
int emitter = -1, strength = -1, lifeSpan = -1;

int __fastcall BlurShown(void* self, void*, void* view) { return blur ? shown(self, view) : 0; }
void* __fastcall DepthAndBloom(void* memory, void*, void* effect, void* settings) {
    char* made = ((char*(__thiscall*)(void*, void*, void*))0xFDB380)(memory, effect, settings);
    if (!depth && made) ub::At<float>(made, 0x10) = ub::At<float>(made, 0x14) = 0;       // MaxNearBlurAmount, MaxFarBlurAmount
    return made;
}
void Streaks(ub::ScriptCall& c) {
    if (lines) return c.original();
    void*& now = c.field<void*>(emitter);
    if (now) ub::At<float>(now, lifeSpan) = .001f;
    now = nullptr;
    c.field<float>(strength) = 0;
}

bool Early() {
    hasBlur = ub::HookFn(0x12CBC00, (void*)BlurShown, (void**)&shown, "\x83\x3D\x58\xA7\xFF\x01\x00", 7, "motion blur switch");
    hasDepth = ub::PatchCall(0xFDB525, 0xFDB380, (void*)DepthAndBloom, "depth of field switch");
    blur = ub::CfgBool("Graphics", "MotionBlur", true);
    depth = ub::CfgBool("Graphics", "DepthOfField", true);
    lines = ub::CfgBool("Graphics", "SpeedLines", true);
    return hasBlur && hasDepth;
}
void Ready() {
    if (hasBlur) ub::RegisterMenuSetting("Graphics", "MotionBlur", [](const char* v) { blur = *v != '0'; });
    if (hasDepth) ub::RegisterMenuSetting("Graphics", "DepthOfField", [](const char* v) { depth = *v != '0'; });
    void* manager = ub::FindObject("Class", "TdGame.TdHudEffectManager");
    emitter = ub::FieldOffset(manager, "StreakEffectEmitter");
    strength = ub::FieldOffset(manager, "StreakEffectStrength");
    lifeSpan = ub::FieldOffset(ub::FindObject("Class", "Engine.Actor"), "LifeSpan");
    if (emitter >= 0 && strength >= 0 && lifeSpan >= 0 && ub::HookScript("TdGame.TdHudEffectManager.UpdateStreakEffect", Streaks))
        ub::RegisterMenuSetting("Graphics", "SpeedLines", [](const char* v) { lines = *v != '0'; });
    else ub::Log("SKIP speed line switch: missing effect fields");
    ub::Log("PictureEffects: motion blur %s, depth of field %s, speed lines %s", blur ? "on" : "off", depth ? "on" : "off", lines ? "on" : "off");
}
} // namespace
UB_MODULE(picture_effects, "PictureEffects", Early, Ready, nullptr, nullptr);
