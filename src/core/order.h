#pragma once
#include "core.h"
#include "parts.h"
#include <cstring>

namespace ub::parts {
struct Entry { const char* name; Part owner; unsigned hosts; };

// The original reverse link order, including the optional PlayPictures inserted
// at the head by Play during Early. A shared module needs any one of its hosts.
inline constexpr Entry order[] = {
#ifndef UB_RELEASE
    { "PlayPictures",          Harness, Harness },
#endif
    { "SlowFrames",            Core, Core },
    { "LoadAlso",              Core, Core },
    { "Sound",                 Sound, Sound },
    { "OfflineTrials",         Interface, Interface },
    { "Saves",                 Interface, Interface },
    { "Startup",               Interface, Interface },
    { "Countdown",             Interface, Interface },
    { "UnlockTrials",          Interface, Interface },
    { "Menu",                  Core, Core },
    { "HUDScale",              Interface, Interface },
    { "SharpHUD",              Interface, Interface },
    { "MenuHighlight",         Graphics, Graphics },
    { "SharpFonts",            Interface, Interface },
    { "OverlayStyle",          Interface, Interface },
    { "FrameRateCounter",      Interface, Interface },
    { "Practice",              Interface, Interface },
    { "Splits",                Interface, Interface },
    { "WindowMessages",        Core, Core },
    { "CloseRequest",          Core, Interface },
    { "WorldChange",           Core, Core },
    { "RenderWaits",           Speed, Speed },
    { "FastVisibility",        Speed, Speed },
    { "EdgeSmoothing",         Graphics, Graphics },
    { "SmoothArms",            Graphics, Graphics },
    { "FastSmallPictures",     Speed, Speed },
    { "FastCloth",             Speed, Speed },
    { "SceneryDistance",       Graphics, Graphics },
    { "Fsr31",                 Graphics, Graphics },
    { "Supersampling",         Speed, Speed },
    { "SceneScale",            Speed, Speed },
    { "Reflections",           Graphics, Graphics },
    { "Quality",               Graphics, Graphics },
    { "Precision",             Graphics, Graphics },
    { "PictureEffects",        Graphics, Graphics },
    { "Bloom",                 Graphics, Graphics },
    { "ParticleReset",         Core, Rate | Speed | Graphics | Interface },
    { "ParticleObjects",       Core, Core },
    { "QuickShapes",           Core, Core },
    { "OverlayWait",           Speed, Speed },
    { "OfficeWindows",         Graphics, Graphics },
    { "MotionBlur",            Rate, Rate },
    { "LiveMirrors",           Graphics, Graphics },
    { "LessRenderWork",        Speed, Speed },
    { "HDR",                   Graphics, Graphics },
    { "GlassShine",            Graphics, Graphics },
    { "GlassReflections",      Graphics, Graphics },
    { "FloorReflections",      Graphics, Graphics },
    { "FieldOfView",           Graphics, Graphics },
    { "FastDraw",              Speed, Speed },
    { "GraphicsEffects",       Graphics, Graphics },
    { "TemporalInputs",        Graphics, Graphics },
    { "CityMirrors",           Graphics, Graphics },
    { "CharacterShadows",      Graphics, Graphics },
    { "CharacterLight",        Graphics, Graphics },
    { "CharacterDetail",       Graphics, Graphics },
    { "CharacterModels",       Graphics, Graphics },
    { "Renderer",              Core, RendererHosts },
    { "AmbientOcclusion",      Graphics, Graphics },
    { "Turning",               Rate, Rate },
    { "StockWindows",          Rate, Rate },
    { "MoveTiming",            Rate, Rate },
    { "PawnPhysics",           Rate, Rate },
    { "PawnMoves",             Rate, Rate },
    { "Pace",                  Rate, Rate },
    { "NativeMoves",           Rate, Rate },
    { "Look",                  Rate, Rate },
    { "Loading",               Rate, Rate },
    { "Smoothing",             Rate, Rate },
    { "Rate",                  Rate, Rate },
    { "Engine62",              Rate, Rate },
    { "CameraMotion",          Rate, Rate },
    { "ExactClock",            Rate, Rate },
    { "EngineRates",           Rate, Rate },
    { "SmoothAnimation",       Rate, Rate },
    { "AI",                    Rate, Rate },
    { "PhysicsRate",           Rate, Rate },
    { "Glide",                 Core, Rate | Glass },
    { "EffectsPhysics",        Rate, Rate },
    { "Debris",                Glass, Glass },
    { "EffectsCores",          Core, Rate | Speed | Glass },
    { "ClothGlide",            Rate, Rate },
    { "ClothPhysics",          Rate, Rate },
    { "MouseTurn",             Core, Rate | Interface },
    { "MouseSpeed",            Interface, Interface },
    { "Mouse",                 Interface, Interface },
    { "QuickKeys",             Interface, Interface },
    { "AnalogKeys",            Core, Rate | Interface },
    { "Controller",            Interface, Interface },
    { "XInput",                Core, Rate | Interface },
    { "GameSir",               Interface, Interface },
    { "Input",                 Interface, Interface },
#ifndef UB_RELEASE
    { "Watch",                 Harness, Harness },
    { "HarnessWaitLog",        Harness, Harness },
    { "UserDir",               Harness, Harness },
    { "Trace",                 Harness, Harness },
    { "Tour",                  Harness, Harness },
    { "ListTextures",          Harness, Harness },
    { "StepTrace",             Harness, Harness },
    { "Start",                 Harness, Harness },
    { "HarnessSlow",           Harness, Harness },
    { "Shots",                 Harness, Harness },
    { "ShadowLook",            Harness, Harness },
    { "Play",                  Harness, Harness },
    { "HarnessOverlaySilent",  Harness, Harness },
    { "HarnessNewBuffers",     Harness, Harness },
    { "HarnessHitch",          Harness, Harness },
    { "HarnessGpu",            Harness, Harness },
    { "HarnessGlass",          Harness, Harness },
    { "HarnessDelay",          Harness, Harness },
    { "HarnessCleanup",        Harness, Harness },
    { "HarnessCharDraws",      Harness, Harness },
    { "CaptureProbe",          Harness, Harness },
#endif
    { "SpareTime",             Speed, Speed },
    { "CleanupTimer",          Speed, Speed },
    { "Smooth",                Speed, Speed },
    { "QuickRestart",          Speed, Speed },
    { "LessGameWork",          Speed, Speed },
    { "Heap",                  Speed, Speed },
    { "FastTick",              Speed, Speed },
    { "FastLoad",              Speed, Speed },
    { "FastMath",              Speed, Speed },
    { "Photo",                 Interface, Interface },
    { "CrashLog",              Core, Core },
};

inline const Entry* Lookup(const char* name) {
    for (auto& entry : order) if (!strcmp(entry.name, name)) return &entry;
    return nullptr;
}

// The two halves of Mouse and Input share their original switches.
// Keep the original successful "module ...: on" sequence for log comparisons.
inline const char* Parent(const char* name) {
    if (!strcmp(name, "MouseTurn")) return "Mouse";
    if (!strcmp(name, "XInput") || !strcmp(name, "AnalogKeys")) return "Input";
    return nullptr;
}

// Count owners before filtering hosted modules. Individual [Modules]
// switches still act later and do not remove a part from the installation.
inline unsigned Installed(Module* head) {
    unsigned installed = Core;
    for (Module* m = head; m; m = m->next)
        if (auto entry = Lookup(m->name)) installed |= entry->owner;
    return installed;
}

inline unsigned Selected(Module* head) {
    unsigned mask = Installed(head);
    for (auto& part : choices)
        if (!CfgBool("Parts", part.key, true)) mask &= ~part.bit;
    return mask;
}

inline void Summary(unsigned mask) {
    char included[96]{}, omitted[96]{};
    for (auto& part : choices) {
        auto& list = mask & part.bit ? included : omitted;
        if (*list) strcat_s(list, ", ");
        strcat_s(list, part.label);
    }
    Log("parts: %s (left out: %s)", *included ? included : "none", *omitted ? omitted : "none");
}

// Relink the original objects. Engine62 and the counter change their callbacks in place.
inline Module* Sort(Module* head, unsigned installed) {
    Module* slots[_countof(order)]{};
    while (head) {
        Module* m = head;
        head = m->next;
        m->next = nullptr;
        const Entry* entry = Lookup(m->name);
        if (!entry) { Log("SKIP unknown module %s", m->name); continue; }
        if (!(installed & entry->hosts)) continue;
        Module*& slot = slots[entry - order];
        if (slot) { Log("SKIP duplicate module %s", m->name); continue; }
        slot = m;
    }
    for (unsigned i = _countof(order); i--; ) if (auto m = slots[i]) {
        m->next = head;
        head = m;
    }
    return head;
}
} // namespace ub::parts
