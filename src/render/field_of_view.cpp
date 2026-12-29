// Field of view. Only the projection of the picture changes (call at B404C9 in CalcSceneView). The game's own angle stays 90: mouse and stick
// speed (TdPlayerInput), draw distances (LODDistanceFactor), aim help, the sniper's zoom timers and saved cameras all read that one.
// The setting is horizontal at 16:9. Zooming in fades it out, so the scope keeps its magnification. Cutscene cameras keep their own angle.
// FillScreen: the game always draws 16:9 and leaves black bars on every other screen (Camera.UpdateCamera). With it a wide screen shows more to the
// sides at the same height, a narrow one more above and below. Cutscene cameras keep the bars, because their scenes are built for 16:9.
#include "../core/script.h"
#include "field_of_view.h"
#include <cstdlib>

namespace {
using ub::At;
void* cameraActor;                  // class Engine.CameraActor: cutscenes, spectator points, menu background
float wide = 1;                     // tangent of half the wanted angle. 90 degrees = 1
bool sceneToo;                      // first person scenes without control use the setting as well
bool fill, filled;                  // the setting, and whether the picture being set up fills the screen
fov::Fade fade;
void SetFill(bool on);
void* trials;                       // class TdGame.TdSPTimeTrialGame
int gameOffset = -1, fadeOffset = -1;
float edge = 1;                     // cosine from the middle of the picture to its corner when it shows more than the game's own angle, else 1

struct Matrix { float m[16]; };
using Perspective = Matrix*(__thiscall*)(Matrix*, float half, float width, float height, float nearest);

char* Player() {
    char* engine = ub::Global<char*>(0x1FF8B20);
    return engine && At<int>(engine, 0x2C0) > 0 ? **(char***)(engine + 0x2BC) : nullptr;
}

// Width to height of the window, 0 when it is 16:9 anyway.
float Shape() {
    char* client = At<char*>(ub::Global<char*>(0x1FF8B20), 0x2C8);
    void* view = client ? At<void*>(client, 0x44) : nullptr;
    if (!view) return 0;
    using Size = unsigned(__thiscall*)(void*);
    const float w = float(((Size)ub::VT(view, 8))(view)), h = float(((Size)ub::VT(view, 12))(view));
    return w > 0 && h > 0 && std::fabs(w / h - fov::kShape) > .01f ? w / h : 0;
}
bool Filmed(const char* camera) {
    const void *now = At<void*>(camera, 0x4F0), *next = At<void*>(camera, 0x51C);
    return !cameraActor || (now && ub::IsA(now, cameraActor)) || (next && ub::IsA(next, cameraActor));
}

// The three tutorial time trials keep the flag of the tutorial's first scene until the countdown is over.
bool TimeTrial() {
    char *world = ub::Global<char*>(0x1FFBCA4), *level = world ? At<char*>(world, 0x50) : nullptr;
    char* info = level && At<int>(level, 0x40) > 0 ? **(char***)(level + 0x3C) : nullptr;
    const void* game = info && gameOffset >= 0 ? At<void*>(info, gameOffset) : nullptr;
    return game && trials && ub::IsA(game, trials);
}

// The part of the setting this picture gets, 0 to 1.
float Share(const char* controller, const char* camera) {
    const void *now = At<void*>(camera, 0x4F0), *next = At<void*>(camera, 0x51C);
    const bool scene = (At<unsigned>(controller, 0x2EC) & 0x4000) != 0 && !TimeTrial();  // bCinematicMode
    const bool black = fadeOffset >= 0 && At<unsigned>(camera, 0x1D0) & 4 && At<float>(camera, fadeOffset) >= 1;          // bEnableFading, FadeAmount
    const float own = fade.To(scene && !sceneToo ? 0.f : 1.f, controller, ub::Now(), black);
    const auto of = [&](const void* target) { return target && cameraActor && ub::IsA(target, cameraActor) ? 0.f : own; };
    const float left = At<float>(camera, 0x548), whole = At<float>(camera, 0x54C);      // BlendTimeToGo, BlendParams.BlendTime
    return next && left > 0 && whole > 0 ? fov::Mix(of(now), of(next), 1 - left / whole) : of(now);
}

// The row in the menu. On a 16:9 picture it would do nothing, so it comes with the first picture of another shape, whichever screen or window that is on.
void Offer() {
    static bool there;
    if (!there && (fill || Shape())) there = ub::RegisterMenuSetting("Graphics", "FillScreen", [](const char* v) { SetFill(*v == '1'); });
}

Matrix* __fastcall Build(Matrix* out, void*, float half, float width, float height, float nearest) {
    const auto original = (Perspective)0x583880;
    ub::Shared().shownFov = 0;
    edge = 1;
    filled = false;
    Offer();
    char* player = wide != 1 || fill ? Player() : nullptr;
    char* controller = player ? At<char*>(player, 0x40) : nullptr;
    char* camera = controller ? At<char*>(controller, 0x2D0) : nullptr;
    if (!camera) return original(out, half, width, height, nearest);
    const float shape = fill && !Filmed(camera) ? Shape() : 0, before = half;
    if (shape) { filled = true; half = fov::Fill(half, shape); width = shape; height = 1; }
    if (At<unsigned>(camera, 0x1D0) & 1) return original(out, half, width, height, nearest);              // bLockedFOV: the FOV command
    const float share = Share(controller, camera), factor = 1 + (fov::Factor(before, wide) - 1) * share;
    if (factor == 1 && !shape) return original(out, half, width, height, nearest);
    const float angle = std::min(fov::Widen(half, factor), fov::kWidest);
    ub::Shared().shownFov = angle * 114.591559f;
    edge = 1 / fov::Corner(angle, width / height);
    return original(out, angle, width, height, fov::Nearest(before, angle, width / height, nearest));
}

// The next call in CalcSceneView shrinks the picture to 16:9. It directly follows Build, for the same picture.
void __fastcall Bars(void* view, void*, float shape, int* x, int* y, int* w, int* h) {
    if (!filled) ((void(__thiscall*)(void*, float, int*, int*, int*, int*))0xB72990)(view, shape, x, y, w, h);
}
// The scene is drawn into buffers as high as 16:9 needs. CE8B30 skips that for scene captures, with the setting for everything.
void Buffers(bool real) {
    static bool now;
    if (real && !now) now = ub::PatchBytes(0xCE8B30, "\xEB", "\x75", 1, "scene buffers in the screen's shape");
    else if (!real && now) now = !ub::PatchBytes(0xCE8B30, "\x75", "\xEB", 1, "scene buffers in the screen's shape");
}
void SetFill(bool on) { fill = on; Buffers(on); }

// SeqAct_CrowdSpawner lets people appear in the street where the camera has not looked for a while, by the cosine of the game's own angle (+148).
// In a wider picture they would pop up at its edges. xmm0 and xmm1 are free here, and the flags of the comparison go on to the jump behind it.
__declspec(naked) void InView() {
    __asm {
        movss xmm1, dword ptr [esi + 148h]
        minss xmm1, edge
        comiss xmm3, xmm1
        ret
    }
}
bool CallAt(uintptr_t at, void* fn, const char* expect, size_t len, const char* what) {
    uint8_t bytes[16];
    memset(bytes, 0x90, sizeof bytes);
    bytes[0] = 0xE8;
    const uintptr_t offset = (uintptr_t)fn - (at + 5);
    memcpy(bytes + 1, &offset, sizeof offset);
    return ub::PatchBytes(at, bytes, expect, len, what);
}

bool Early() {
    return ub::PatchCall(0xB404C9, 0x583880, (void*)Build, "field of view") &&
           ub::PatchCall(0xB4050C, 0xB72990, (void*)Bars, "bars beside the picture") &&
           CallAt(0xFBE0E6, (void*)InView, "\x0F\x2F\x9E\x48\x01\x00\x00", 7, "people appearing in the street");
}
void Set(const char* v) { wide = fov::Tangent(float(atof(v))); }
void Ready() {
    cameraActor = ub::FindObject("Class", "Engine.CameraActor");
    trials = ub::FindObject("Class", "TdGame.TdSPTimeTrialGame");
    gameOffset = ub::FieldOffset(ub::FindObject("Class", "Engine.WorldInfo"), "Game");
    fadeOffset = ub::FieldOffset(ub::FindObject("Class", "Engine.Camera"), "FadeAmount");
    wide = fov::Tangent(ub::CfgFloat("Graphics", "FieldOfView", 90));
    sceneToo = ub::CfgBool("Graphics", "CutsceneView", false);
    ub::RegisterMenuSetting("Graphics", "FieldOfView", Set);
    ub::RegisterMenuSetting("Graphics", "CutsceneView", [](const char* v) { sceneToo = *v == '1'; });
    SetFill(ub::CfgBool("Graphics", "FillScreen", false));
    ub::Log("FieldOfView: tangent %.3f, scenes %s, cutscene cameras %s, time trials %s, fades at %X", wide, sceneToo ? "too" : "original", cameraActor ? "known" : "NOT FOUND",
            trials && gameOffset >= 0 ? "known" : "NOT FOUND", fadeOffset);
}
} // namespace
UB_MODULE(field_of_view, "FieldOfView", Early, Ready, nullptr, nullptr);
