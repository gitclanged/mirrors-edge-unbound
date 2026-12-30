// Both raw input and DirectInput reach TdPlayerInput. Adjust only the mouse's
// contribution after smoothing and sensitivity, before FOV, mobility and fractional carry.
#include "../core/script.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {
int mouseX, mouseY, turn, look, sensitivity, pawnOffset, rotation, flags, options;
int dpi, defaultFov;
float speed = 1, lastSensitivity, lastFov;
bool even, hooked;
bool (*original62)();
void* tdInput;

bool Stock() { return original62 && original62(); }
float Factor(float value) {
    return std::isfinite(value) ? std::clamp(value, .05f, 4.f) : 1.f;
}
// Called for both PlayerInput and Engine62's preview of pending counts.
// The latter always sees the original response in Original 62.
void Adjust(float& x, float& y, bool steep) {
    if (Stock()) return;
    x *= even && steep ? speed / .4f : speed;
    y *= even ? speed / 1.78f : speed;
}

// Level view, normal mobility, no zoom, default axis bindings. Zero means unknown.
double Cm() {
    if (!(dpi > 0 && lastSensitivity > 0 && lastFov > 0)) return 0;
    return 65536. * 2.54 / (dpi * double(lastSensitivity) * (lastFov * .01111f) * (Stock() ? 1 : speed));
}
void Report() {
    double cm = Cm();
    if (cm > 0) ub::Log("MouseSpeed: %.2f cm per level turn at %d DPI, sensitivity %.4g, FOV %.1f, factor %.2f",
                        cm, dpi, lastSensitivity, lastFov, Stock() ? 1.f : speed);
}
void Input(ub::ScriptCall& c) {
    c.original();
    if (!ub::IsA(c.self, tdInput)) return;
    void* pc = c.field<void*>(0x28); // Outer
    static bool previousStock;
    if (dpi > 0 && pc && (lastSensitivity != c.field<float>(sensitivity) ||
                          lastFov != ub::At<float>(pc, defaultFov) || previousStock != Stock())) {
        previousStock = Stock();
        lastSensitivity = c.field<float>(sensitivity);
        lastFov = ub::At<float>(pc, defaultFov);
        Report();
    }
    if ((!even && speed == 1) || Stock()) return;
    float x = c.field<float>(mouseX), y = c.field<float>(mouseY);
    if (!x && !y) return;
    void* pawn = pc ? ub::At<void*>(pc, pawnOffset) : nullptr;
    bool steep = pawn && std::abs(int16_t(ub::At<int>(pc, rotation) - ub::At<int>(pawn, rotation))) >= 11469;
    unsigned bits = c.field<unsigned>(flags);
    // TdPlayerInput applies both inversions to the combined look axis before
    // ProcessInputMatching, including gamepad inversion when that pad is in use.
    if (bits & 2) y = -y;
    if ((bits & 1) && (c.field<unsigned>(options) & 4)) y = -y;
    float adjustedX = x, adjustedY = y;
    Adjust(adjustedX, adjustedY, steep);
    // The script already added x and y to the two stick axes and applied inversion.
    float& yaw = c.field<float>(turn);
    float& pitch = c.field<float>(look);
    if (adjustedX != x) yaw = (yaw - x) + adjustedX;
    if (adjustedY != y) pitch = (pitch - y) + adjustedY;
}
bool Set(bool uniform, float value) {
    value = Factor(value);
    if (!hooked && (uniform || value != 1 || dpi > 0)) {
        // The VM skips the empty PostProcessInput body. The following final
        // function runs at the same point, immediately before the FOV math.
        hooked = ub::HookScript("Engine.PlayerInput.ProcessInputMatching", Input);
        if (!hooked) return false;
    }
    even = uniform;
    speed = value;
    Report();
    return true;
}
bool Early() {
    return ub::Offer("MouseTurnCm", (void*)Cm) && ub::Offer("AdjustMouse", (void*)Adjust);
}
void Ready() {
    original62 = (bool(*)())ub::Want("Original62");
    auto in = tdInput = ub::FindObject("Class", "TdGame.TdPlayerInput");
    mouseX = ub::FieldOffset(in, "aMouseX");
    mouseY = ub::FieldOffset(in, "aMouseY");
    turn = ub::FieldOffset(in, "aTurn");
    look = ub::FieldOffset(in, "aLookUp");
    sensitivity = ub::FieldOffset(in, "MouseSensitivity");
    flags = ub::FieldOffset(in, "bInvertMouse");
    options = ub::FieldOffset(in, "bInvertGamepadYAxis");
    auto controller = ub::FindObject("Class", "TdGame.TdPlayerController");
    pawnOffset = ub::FieldOffset(controller, "myPawn");
    defaultFov = ub::FieldOffset(controller, "DefaultFOV");
    rotation = ub::FieldOffset(ub::FindObject("Class", "Engine.Actor"), "Rotation");
    if (mouseX < 0 || mouseY < 0 || turn < 0 || look < 0 || sensitivity < 0 ||
        flags != 0xE4 || options != 0x170 || pawnOffset < 0 || rotation < 0 || defaultFov < 0)
        return ub::Log("SKIP mouse speed: missing input fields");
    dpi = ub::CfgInt("Input", "MouseDPI", 0);
    if (!Set(ub::CfgBool("Input", "EvenMouse", false), ub::CfgFloat("Input", "MouseSpeed", 1))) return;
    ub::RegisterMenuSetting("Input", "EvenMouse", [](const char* v) { Set(*v == '1', speed); });
    ub::RegisterMenuSetting("Input", "MouseSpeed", [](const char* v) { Set(even, float(atof(v))); });
}
} // namespace
UB_MODULE(mouse_speed, "MouseSpeed", Early, Ready, nullptr, nullptr);
