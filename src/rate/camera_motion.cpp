// Scale only the first-person animation result, before CalcCamera applies its axis mapping,
// checks collisions and saves PlayerCameraRotation. The eye position and aim cache stay linked.
#include "../core/script.h"
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {
struct Rotation { int pitch, yaw, roll; };
using Animation = void(__thiscall*)(void*, void*, Rotation*);
constexpr uintptr_t site = 0x11A89F6, target = 0x12B5690;
int movement, animation, percent = 100;
bool (*original62)();

bool FullTurn(int state) {
    switch (state) {
    case 72: case 77:                         // uncontrolled fall and stumble, not ordinary airtime
    case 91:                                  // skill roll
    case 24: case 25: case 50:                 // forced half turns
    case 74: case 93:                          // scripted animation and cinematics
        return true;
    default: return false;
    }
}
void Reduce(void* pawn, Rotation& delta) {
    if (percent == 100 || (original62 && original62()) ||
        FullTurn(ub::At<uint8_t>(pawn, movement)) || FullTurn(ub::At<uint8_t>(pawn, animation))) return;
    // Skeletal camera noise (including SeqAct_TdCameraShake) is already in this rotation.
    // A wrapped angle of 65535 means -1. Scaling it unsigned would turn the camera around.
    auto scale = [](int value) { return int(std::round(int16_t(value) * (percent / 100.f))); };
    delta = {scale(delta.pitch), scale(delta.yaw), scale(delta.roll)};
}
void __fastcall Animate(void* pawn, void*, void* location, Rotation* rotation) {
    ((Animation)target)(pawn, location, rotation);
    Reduce(pawn, *rotation);
}
bool Set(int value) {
    if (value < 0 || value > 100 || value % 25) value = 100;
    if ((value == 100) != (percent == 100)) {
        if (ub::Global<uint8_t>(site) != 0xE8) {
            ub::Log("SKIP camera motion: unexpected opcode at %08X", unsigned(site));
            return false;
        }
        if (value == 100) {
            if (!ub::PatchCall(site, (uintptr_t)Animate, (void*)target, "restore camera animation")) return false;
        } else if (!ub::PatchCall(0x11A89F6, 0x12B5690, (void*)Animate, "camera animation")) return false;
    }
    percent = value;
    return true;
}
void Ready() {
    original62 = (bool(*)())ub::Want("Original62");
    auto pawn = ub::FindObject("Class", "TdGame.TdPawn");
    movement = ub::FieldOffset(pawn, "MovementState");
    animation = ub::FieldOffset(pawn, "AnimationMovementState");
    if (movement < 0 || animation < 0) return ub::Log("SKIP camera motion: missing movement states");
    if (Set(ub::CfgInt("Rate", "CameraMotion", 100)))
        ub::RegisterMenuSetting("Rate", "CameraMotion", [](const char* v) { Set(atoi(v)); });
}
} // namespace
UB_MODULE(camera_motion, "CameraMotion", nullptr, Ready, nullptr, nullptr);
