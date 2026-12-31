// Script smoothing and the fraction left over when the game truncates a turn.
// Keep both with the core for fixed-world previews and for play without raw input.
#include "../core/script.h"
#include <cmath>
#include <cstring>

namespace {
// ---- in the scripts
int oTurn = -1, oLook, oPawn;
enum class Smoothing { Auto, Off, On };
Smoothing smoothing;
bool fixedWorld;
// Touchpad and gyro turn by exact angles. The original's smoothing guesses
// the report rate from the number of axis events in a step. They add one per
// picture, so at 500 pictures a second only a quarter of the turn was left.
// A step with such movement does without it and drops no fraction either.
bool hooked, exact;
bool ExactLook() { return hooked && (exact = true); }
constexpr unsigned smoothMask = 0x800; // PlayerInput.bEnableMouseSmoothing
void SetSmoothing(const char* v) {
    smoothing = !strcmp(v,"1") ? Smoothing::On : !strcmp(v,"0") ? Smoothing::Off : Smoothing::Auto;
}
bool Smooth(bool game) {
    if (exact) return false;
    return smoothing == Smoothing::Auto ? fixedWorld && game : smoothing == Smoothing::On;
}
struct Carry {
    double rest = 0;
    // What to feed so that int(value * scale) loses nothing over time.
    float Add(float v, double scale) { if (v == 0) return v; double want = v * scale + rest; rest = want - std::trunc(want); return (float)(want / scale); }
} g_turn, g_look;
void AfterInput(ub::ScriptCall& c) {
    // The script tests this bit before calling SmoothMouse. Scope overrides
    // to PlayerInput, preserving the configured value and all other flags.
    auto& flags = c.field<unsigned>(0xE4);
    const unsigned before = flags & smoothMask;
    const unsigned wanted = Smooth(before != 0) ? smoothMask : 0;
    if (before != wanted) flags ^= smoothMask;
    c.original();
    if (before != wanted) flags = (flags & ~smoothMask) | before;
    const bool carry = !fixedWorld || exact;
    if (exact) c.field<uint8_t>(0x155) = c.field<uint8_t>(0x156) = 0; // SmoothMouse did not run to clear the counts
    exact = false;
    if (!carry) return;
    char* pc = ub::At<char*>(c.self, 0x28); char* pawn = pc ? ub::At<char*>(pc, oPawn) : nullptr;
    // TdPlayerController.UpdateRotation turns slower when the view is far from the body's pitch.
    double scale = 1; if (pawn) scale = std::fabs((double)(short)(ub::At<int>(pc, 0xF4) - ub::At<int>(pawn, 0xF4))) / 16384 + 0.3 >= 1 ? 0.4 : 1;
    float& turn = c.field<float>(oTurn); float& look = c.field<float>(oLook);
    turn = g_turn.Add(turn, scale); look = g_look.Add(look, 1);
}

void Ready() {
    void* in = ub::FindObject("Class", "TdGame.TdPlayerInput"); oTurn = ub::FieldOffset(in, "aTurn"); oLook = ub::FieldOffset(in, "aLookUp"); oPawn = ub::FieldOffset(ub::FindObject("Class", "Engine.Controller"), "Pawn");
    if (oTurn < 0 || oLook < 0 || oPawn < 0 || ub::FieldOffset(in,"bEnableMouseSmoothing") != 0xE4 ||
        ub::FieldOffset(in,"bXAxis") != 0x155 || ub::FieldOffset(in,"bYAxis") != 0x156) {
        ub::Log("SKIP mouse turn: unexpected PlayerInput fields");
        return;
    }
    hooked = ub::HookScript("TdGame.TdPlayerInput.PlayerInput", AfterInput);
    if (!hooked) return;
    char value[16];
    ub::CfgStr("Input","MouseSmoothing","auto",value,sizeof value);
    SetSmoothing(value);
    ub::RegisterMenuSetting("Input","MouseSmoothing",SetSmoothing);
}
bool Early() { return ub::Offer("ExactLook", (void*)ExactLook); }
} // namespace
UB_MODULE(mouseTurn, "MouseTurn", Early, Ready, nullptr, nullptr);

// The fixed world can have several pictures between two PlayerInput calls.
// Reading the carry does not consume raw input or modify either accumulator.
namespace ub {
void MouseWorldMode(bool fixed) {
    fixedWorld = fixed;
    exact = false;
    g_turn = g_look = {};
}
void PreviewTurn(float turn, float look, double scale, int& yaw, int& pitch) {
    yaw = turn ? int(turn * scale + (fixedWorld && !exact ? 0 : g_turn.rest)) : 0;
    pitch = look ? int(look + (fixedWorld && !exact ? 0 : g_look.rest)) : 0;
}
bool OriginalMouseSmoothing(bool game) { return Smooth(game); }
}
