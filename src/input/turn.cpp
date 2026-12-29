// Script smoothing and the fraction left over when the game truncates a turn.
// Keep both with the core for fixed-world previews and for play without raw input.
#include "../core/script.h"
#include <cmath>

namespace {
// ---- in the scripts
int oTurn = -1, oLook, oPawn, oAMouse = -1;
bool g_smoothing;                                                                           // the original one
void Smooth(ub::ScriptCall& c) { if (g_smoothing) c.original(); else *(float*)c.result = c.local<float>(oAMouse); }   // counts in, counts out
struct Carry {
    double rest = 0;
    // What to feed so that int(value * scale) loses nothing over time.
    float Add(float v, double scale) { if (v == 0) return v; double want = v * scale + rest; rest = want - std::trunc(want); return (float)(want / scale); }
} g_turn, g_look;
void AfterInput(ub::ScriptCall& c) {
    c.original();
    char* pc = ub::At<char*>(c.self, 0x28); char* pawn = pc ? ub::At<char*>(pc, oPawn) : nullptr;
    // TdPlayerController.UpdateRotation turns slower when the view is far from the body's pitch.
    double scale = 1; if (pawn) scale = std::fabs((double)(short)(ub::At<int>(pc, 0xF4) - ub::At<int>(pawn, 0xF4))) / 16384 + 0.3 >= 1 ? 0.4 : 1;
    float& turn = c.field<float>(oTurn); float& look = c.field<float>(oLook);
    turn = g_turn.Add(turn, scale); look = g_look.Add(look, 1);
}

void Ready() {
    void* in = ub::FindObject("Class", "TdGame.TdPlayerInput"); oTurn = ub::FieldOffset(in, "aTurn"); oLook = ub::FieldOffset(in, "aLookUp"); oPawn = ub::FieldOffset(ub::FindObject("Class", "Engine.Controller"), "Pawn");
    if (void* f = ub::FindObject("Function", "Engine.PlayerInput.SmoothMouse")) oAMouse = ub::FieldOffset(f, "aMouse");
    g_smoothing = ub::CfgBool("Input", "MouseSmoothing", false);
    if (oAMouse >= 0 && ub::HookScript("Engine.PlayerInput.SmoothMouse", Smooth)) ub::RegisterMenuSetting("Input", "MouseSmoothing", [](const char* v) { g_smoothing = *v != '0'; });
    if (oTurn >= 0 && oLook >= 0 && oPawn >= 0) ub::HookScript("TdGame.TdPlayerInput.PlayerInput", AfterInput); else ub::Log("SKIP mouse fractions: missing fields");
}
} // namespace
UB_MODULE(mouseTurn, "MouseTurn", nullptr, Ready, nullptr, nullptr);

// The fixed world can have several pictures between two PlayerInput calls.
// Reading the carry does not consume raw input or modify either accumulator.
namespace ub {
void PreviewTurn(float turn, float look, double scale, int& yaw, int& pitch) {
    yaw = turn ? int(turn * scale + g_turn.rest) : 0;
    pitch = look ? int(look + g_look.rest) : 0;
}
bool OriginalMouseSmoothing() { return g_smoothing; }
}
