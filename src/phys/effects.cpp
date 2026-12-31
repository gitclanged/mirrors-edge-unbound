// Effects physics (particles, cloth, debris) must not set the frame rate.
//
// Stock: the particle compartment runs one full step per rendered frame, and the game thread waits for every compartment before it goes
// on. In a glass-heavy scene that is two thirds of each frame, and it grows with the frame rate.
// Here: effects step on their own clock, and the engine's own double-buffered scene (present in the game, off in the levels) lets the
// game thread wait for the primary scene only. If the effects of the previous step are still being computed when the next frame starts,
// no new step begins: the time is kept and added to the next one. The player does not use these scenes for movement.
// "Double-buffered" is the engine's name for keeping two copies of the physics state. No frame or input is queued.
//
// Big chunks of glass, crates and other loose objects are rigid bodies in the main scene, so they also stand still in a frame without a step.
// Such a frame draws them where their own speed takes them. Only the picture changes: the game and the physics keep the real place.
#include "../core/core.h"
#include "../rate/engine62_scene.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <cstdlib>
#include <cstring>
#include <cstdio>

namespace {
bool g_buffered, g_async, g_debris; float g_rate;
void* oInitScene;
using Start_t = void(__fastcall*)(void*, void*, float); Start_t oStart;      // starts the step of this tick
using Wait_t = void(__fastcall*)(void*, void*); Wait_t oWait;                // waits for the primary scene
using Scene_t = void*(__fastcall*)(void*, void*);
float g_owed, g_due, g_longest, g_apartFrom; char* g_info; bool g_open; int g_steps, g_skips; double g_started, g_apart, g_waited;

struct Timing { uint32_t fixed; float step; int maxSteps; };                 // WorldInfo.PhysicsTimings, one per scene part
constexpr unsigned kTimings = 0xDA8;                                         // 0 primary, 1 rigid debris, 2 particles, 3 cloth, 4 soft bodies

// maxSteps is more than a limit: the engine's particle clock (0xF8EDD0, see Clock below) waits until that many steps are due. With 4, glass moved
// only 15 times a second. So ask for exactly the whole steps that are due. `due` is the time they have not used yet. Asking for one too few is
// harmless, it stays due: hence the small margin.
// Stretch the four available steps together when the requested clock cannot keep up.
// A major hitch still gets the old bounded catch-up. The main scene itself allows 0.1 s.
bool Stretch(float dt, float rate) { return dt <= .1f && dt * rate > 4; }
int StepsDue(float& due, float dt, float rate) {
    if (Stretch(dt, rate)) return 4;
    due += dt; int n = std::clamp((int)(due * rate - 0.02f), 1, 4);
    if (due * rate >= n) due -= n / rate;
    due = std::min(due, 1 / rate); return n;
}
// Time for the particles in this frame: the whole steps that are due, at most four like above. The rest is kept for the next frame.
float Whole(float& kept, float dt, float rate) {
    if (rate <= 0 || Stretch(dt, rate)) return dt;
    kept += dt; int n = std::clamp((int)(kept * rate + 1e-4f), 0, 4);
    kept = std::min(kept - n / rate, 1 / rate); return n / rate;
}
// Time that waits for the next step. The main scene drops what is beyond its own limit, so more is not kept, and the next frame's time still comes on top.
// A frame never waits for the effects, however late they are: loose objects and glass then move slower for a moment. Waiting at the limit locked the
// game. With 8,000 shards in an office a step took 120 ms, that made the next frame too long to leave one out, and so on at 8 FPS until all glass lay still.
float Owe(float owed, float dt, float limit) { return std::max(owed, std::min(owed + dt, limit - dt)); }
// With EngineRate=62 a missed call costs a whole step of 1/62 s, the next chance comes that late. So effects that are almost done get a moment. Not more:
// where glass falls on a place with many triangles a step of the effects takes up to 17 ms, and waiting for it stopped the picture for 90 ms.
constexpr double kMoment = 0.001;
template <class Check, class Clock> bool Done(Check check, Clock now, bool worldStep) {
    if (check()) return true;
    if (worldStep) for (const double until = now() + kMoment; now() < until; YieldProcessor()) if (check()) return true;
    return false;
}
// EffectsRate=0 normally uses the original limits: at most 1 step of 0.02 s for particles, 2 for cloth and debris. Time that waited for a late step
// exceeded that and was dropped, and shards then fell in slow motion. So a step that comes late may be two. Not more: each one makes the next call later
// still, and with four a place with 17 ms a step ended at one call every 81 ms, longer than the pictures between can cover.
int StepsOwed(int stock, float step, float dt) { return step > 0 ? std::max(stock, std::min(2, (int)std::ceil(dt / step - 0.02f))) : stock; }

char* WorldInfo() {
    char* w = ub::Global<char*>(0x1FFBCA4); char* level = w ? ub::At<char*>(w, 0x50) : nullptr;
    char** actors = level ? ub::At<char**>(level, 0x3C) : nullptr;
    return actors ? actors[0] : nullptr;                                     // CurrentLevel->Actors[0]
}
void SetSteps(char* info, float dt) {
    auto t = &ub::At<Timing>(info, kTimings);
    if (g_rate <= 0) {
        // Every frame. Keep the original limits when they fit and the two-step
        // budget for a late call. PreTick restores stock before the next frame.
        if (dt > 0 && dt <= .1f) for (int i = 1; i <= 4; ++i) {
            auto& part = t[i];
            if (part.step > 0 && part.maxSteps > 0 && part.step * part.maxSteps < dt) {
                part.maxSteps = std::max(2, part.maxSteps);
                part.step = std::max(part.step, dt / part.maxSteps);
            }
        }
        return;
    }
    const int count = StepsDue(g_due, dt, g_rate);
    const float step = Stretch(dt, g_rate) ? dt / 4 : 1 / g_rate;
    for (int i = g_debris ? 1 : 2; i <= 4; ++i) t[i] = { t[i].fixed | 1, step, count };
}

// The particle clock (this, dt, ret 4): +44 time kept, +48 time for the particles in this frame, 0 between steps. The original compares with
// the step count of the previous physics step and drops what is longer than that. Below 62 FPS the count changes from frame to frame: pieces
// then aged up to 17 % too slowly and stood still in up to every eighth frame. With one step at a time both give the same.
using Clock_t = void(__fastcall*)(void*, void*, float); Clock_t oClock;
void __fastcall Clock(void* manager, void* edx, float dt) {
    char* info = WorldInfo();
    if (!info || info != g_info || engine62::longStep() || (g_rate <= 0 && dt > .1f)) return oClock(manager, edx, dt);
    ub::At<float>(manager, 0x48) = Whole(ub::At<float>(manager, 0x44), std::min(dt, ub::At<float>(info, 0xDA4)), g_rate);     // MaxPhysicsDeltaTime
}

// New shards and sparks wait in their emitter until the next physics step hands them to PhysX (0xAC1757). The emitter's next update counts them from
// zero again. Without a step in between they were gone, and a burst does not come twice: a window that broke while the effects were busy lost shards.
// So an emitter with waiting pieces pauses until a step has come. It makes up for that time in its next update.
struct Pause { void* emitter; float time; unsigned step; };
template <int N> struct Pauses {
    Pause all[N] = {};
    bool Add(void* emitter, float time, unsigned step) {                     // true: a new pause. An entry of an earlier step belongs to an emitter that is gone
        Pause* free = nullptr;
        for (auto& p : all) if (p.emitter && p.step == step) { if (p.emitter == emitter) { p.time += time; return false; } } else if (!free) free = &p;
        if (free) *free = { emitter, time, step };
        return free != nullptr;
    }
    float Take(void* emitter, unsigned step) {
        for (auto& p : all) if (p.emitter == emitter) { p.emitter = nullptr; return p.step + 1 == step ? p.time : 0; }
        return 0;
    }
};
Pauses<64> g_pauses; bool g_skipped, g_called; unsigned g_handed; int g_kept;
char* Particles() {                                                          // the manager of all PhysX emitters
    char* world = ub::Global<char*>(0x1FFBCA4); char* s = world ? ub::At<char*>(world, 0x160) : nullptr;
    return s ? ub::At<char*>(s, 0x74) : nullptr;
}
bool Pausing(void* emitter, int waiting, float dt) {
    char* manager = g_skipped && waiting > 0 ? Particles() : nullptr;
    if (!manager) return false;
    ((void(__fastcall*)(void*, void*, float))0xF8F260)(manager, nullptr, dt);   // still once per picture: moves and builds the shards of all emitters
    if (g_pauses.Add(emitter, ub::At<float>(manager, 0x48), g_handed)) {
        g_kept += waiting;
        ub::Shared().frameCosts.kept += waiting;
    }
    return true;
}
// Both updates ask first whether their particle system is ready, and leave when it is not.
int __fastcall MeshReady(char* emitter, float* dt) {
    const int waiting = ub::At<int>(emitter, 0x15C);
    if (!Pausing(emitter, waiting, *dt)) return ((int(__fastcall*)(void*, void*))0xE87C40)(ub::At<void*>(ub::At<char*>(emitter, 0x158), 0x60), nullptr);
    if (ub::At<int>(emitter, 0xC4) < 1) ub::At<int>(emitter, 0xC4) = waiting;    // a stopped effect without pieces counts as finished and is removed
    return 0;
}
int __fastcall SpriteReady(char* emitter, float* dt) {
    const bool warmUp = ub::At<uint32_t>(ub::At<char*>(emitter, 8), 0x1E4) & 0x100;     // the original leaves it alone then
    return !warmUp && Pausing(emitter, ub::At<int>(emitter, 0x13C), *dt) ? 0 : ((int(__fastcall*)(void*, void*))0x10AE9E0)(emitter, nullptr);
}
// 0x10AEBA0 puts the last spark of the emitter in the place of one that has died. Waiting sparks are at the end of the list and must stay together there,
// so the last living one takes the place and the dead one goes on from where that was.
int KeepOrder(uint16_t* list, int count, int waiting, int dead) {
    const int last = count - waiting - 1;
    if (waiting <= 0 || dead < 0 || dead >= last) return dead;
    std::swap(list[dead], list[last]); return last;
}
void __fastcall RemoveSpark(char* emitter, void* edx, int dead) {
    ((void(__fastcall*)(void*, void*, int))0x10AEBA0)(emitter, edx, KeepOrder(ub::At<uint16_t*>(emitter, 0x34), ub::At<int>(emitter, 0xC4), ub::At<int>(emitter, 0x13C), dead));
}
__declspec(naked) void MeshSite() { __asm { mov ecx, edi } __asm { lea edx, [esp + 0x2C] } __asm { jmp MeshReady } }      // under dt: ret here, edi, 0x20 of its own, ret
__declspec(naked) void SpriteSite() { __asm { lea edx, [esp + 0x0C] } __asm { jmp SpriteReady } }                         // ret here, esi, ret
// Not 0.1 s at once: the shortest effects last that long, and one that is still at 0 would begin again and fire a second time.
float MadeUp(float now, float missed) { return missed > 0 ? std::max(now, std::min(now + missed, 5 / 62.0f)) : now; }
float __fastcall PieceTime(char* manager, void* emitter) { return MadeUp(ub::At<float>(manager, 0x48), g_pauses.Take(emitter, g_handed)); }
__declspec(naked) void MeshTime() { __asm { mov edx, edi } __asm { jmp PieceTime } }
__declspec(naked) void SpriteTime() { __asm { mov edx, esi } __asm { jmp PieceTime } }

// UParticleSystemComponent::SetLODLevel (0xD58930). Every detail level has a list of its own of the bursts that have been fired. For the new level the
// original marks those that are earlier than the emitter's time. In the original the first update takes that time past 0. Here the particle clock
// can still stand at 0 then, so a burst at 0 counted as new and came again: a breaking window threw out all its shards twice.
struct List { char* data; int count, room; };
bool HasFired(char* emitter) {                                               // then every burst up to now has had its turn
    const int level = ub::At<int>(emitter, 0x0C); if (level < 0 || level >= ub::At<int>(emitter, 0x104)) return false;
    const List& fired = ub::At<List*>(emitter, 0x100)[level];
    for (int i = 0; i < fired.count; ++i) if (((int*)fired.data)[i]) return true;
    return false;
}
void MarkFired(char* emitter) {
    char *detail = ub::At<char*>(emitter, 0x10), *spawn = detail ? ub::At<char*>(detail, 0x5C) : nullptr;
    const int level = ub::At<int>(emitter, 0x0C); if (!spawn || level < 0 || level >= ub::At<int>(emitter, 0x104)) return;
    const List &fired = ub::At<List*>(emitter, 0x100)[level], &bursts = ub::At<List>(spawn, 0x94);                            // count, lowest count, time
    for (int i = 0; i < std::min(fired.count, bursts.count); ++i) if (ub::At<float>(bursts.data + i * 12, 8) <= ub::At<float>(emitter, 0xD4)) ((int*)fired.data)[i] = 1;
}
using SetDetail_t = void(__fastcall*)(char*, void*, int); SetDetail_t oSetDetail;
void __fastcall SetDetail(char* component, void* edx, int level) {
    const List& emitters = ub::At<List>(component, 0x1C0); const int n = std::min(emitters.count, 64); uint64_t fired = 0;
    auto at = [&](int i) { char* e = ((char**)emitters.data)[i]; return e && ub::At<void*>(e, 4) ? e : nullptr; };
    for (int i = 0; i < n; ++i) if (char* e = at(i)) fired |= (uint64_t)HasFired(e) << i;
    oSetDetail(component, edx, level);
    for (int i = 0; i < std::min(n, emitters.count); ++i) if (char* e = at(i)) if (fired >> i & 1) MarkFired(e);
}

void __fastcall Start(void* world, void* edx, float dt) {
    ub::slow::Scope in(ub::Shared().watch.game, "physics start");
    if (!g_buffered) return oStart(world, edx, dt);
    struct Spent {
        double t = ub::Now();
        ~Spent() {
            const float us = float((ub::Now() - t)*1e6);
            ub::Shared().physicsStart += us;
            ub::Shared().frameCosts.physics += us * .001f;
        }
    } spent;
    char* s = ub::At<char*>(world, 0x160);
    g_open = false; g_called = true; char* info = WorldInfo();
    if (info) ub::Shared().frameCosts.dilation = ub::At<float>(info, 0xC2C);
    static char* last; if (info != last) { last = info; g_owed = g_due = 0; }  // time from another level is not owed here
    float limit = 0.1f; if (info) { auto& t = ub::At<Timing>(info, kTimings); if (t.step > 0 && t.maxSteps > 0) limit = t.step * t.maxSteps; }
    if (g_async && s && ub::At<int>(s, 0x78) && ub::At<int>(s, 0x7C)) {       // buffered, and effects still marked as running
        if (void* scene = ((Scene_t)0xF8E0E0)(s, nullptr)) {
            auto check = (bool(__fastcall*)(void*, void*, int, bool))ub::VT(scene, 0x234);   // NxScene::checkResults(all, do not wait)
            if (!Done([&] { return check(scene, nullptr, 1, false); }, ub::Now, ub::Shared().inStep)) {
                g_owed = Owe(g_owed, dt, limit); g_apartFrom += dt; g_longest = std::max(g_longest, g_apartFrom);
                ++g_skips; ++ub::Shared().frameCosts.skipped; g_skipped = true; return;
            }
        }
    }
    const bool late = g_owed > 0; dt += g_owed; g_owed = g_apartFrom = 0; ++g_steps; ++g_handed; g_skipped = false;
    if (info && info == g_info && !engine62::longStep()) {                   // PreTick has kept the stock values first
        SetSteps(info, dt);
        if (late && g_rate <= 0) for (auto t = &ub::At<Timing>(info, kTimings), end = t + 5; ++t < end;) t->maxSteps = StepsOwed(t->maxSteps, t->step, dt);
    }
    oStart(world, edx, dt); g_started = ub::Now(); g_open = true;
}
void __fastcall Wait(void* world, void* edx) {
    ub::slow::Scope in(ub::Shared().watch.game, "physics wait");
    if (!g_buffered) return oWait(world, edx);
    if (!g_open) return;                                                     // no step in this frame, or Finish has waited already
    g_open = false;
    double t = ub::Now(); oWait(world, edx);
    const double wait = ub::Now() - t;
    g_apart += t - g_started; g_waited += wait; ub::Shared().physicsWait += float(wait * 1e6);
    ub::Shared().frameCosts.mainWait += float(wait * 1000);
    ub::Shared().frameCosts.physics += float(wait * 1000);
}

// The game talks to PhysX through a layer of its own (NxdScene, 0x145xxxx to 0x147xxxx). Changes to ordinary bodies made while a step runs wait in a list
// there. Changes to glass, cloth and soft bodies do not: some are refused, some are only complained about in a log the finished game does not have, and then
// done in the middle of the calculation. In the original no step runs any more when the engine makes such changes, because it waits for all of them in every
// frame. With the effects still running, a level restart freed the memory of glass and curtains that PhysX went on writing to: a crash. So these changes let
// the step end first, the way the engine does it. They are rare, creating and deleting mostly.
int g_finished; double g_finishing;
void Finish() {
    char* world = ub::Global<char*>(0x1FFBCA4); char* s = world ? ub::At<char*>(world, 0x160) : nullptr;
    static bool inside; if (inside || !s || !ub::At<int>(s, 0x7C)) return;
    inside = true; const double t = ub::Now(); if (g_open) Wait(world, nullptr);                // the main scene first, as always
    ub::slow::Scope in(ub::Shared().watch.game, "effects fetch");
    const double fetch = ub::Now();
    if (void* scene = ((Scene_t)0xF8E0E0)(s, nullptr)) ((bool(__fastcall*)(void*, void*, int, int, uint32_t*))ub::VT(scene, 0x238))(scene, nullptr, 1, 1, nullptr);    // NxScene::fetchResults
    ub::Shared().frameCosts.finishEffects += float((ub::Now() - fetch) * 1000);
    ub::At<int>(s, 0x7C) = 0; ++g_finished; g_finishing += ub::Now() - t; inside = false;
}
DWORD g_thread; int g_changes[10];
void __fastcall BeforeChange(int kind) { if (g_buffered && GetCurrentThreadId() == g_thread) { ++g_changes[kind]; Finish(); } }

// PhysXCore 2.8.0.7 (+184B40) clamps even zero floor friction to .001 per contact.
// The long-lived ground fog slides much less at short steps. Give it a fluid
// compartment of its own, with the same CPU descriptor as 0xAC51AB. The scene
// owns it and accumulates time across submissions, including late ones. This
// leaves the timing of the original compartment (glass and sparks) alone.
struct CompartmentDesc {
    unsigned type = 1, device = 0xffff0000;
    float grid = 20;
    unsigned x = 8, y = 8, flags = 0;
    float scale = 1;
};
struct FogClock {
    void *scene, *part;
    void* For(void* owner) {
        if (scene == owner) return part;
        scene = owner;
        CompartmentDesc desc;
        part = ((void*(__thiscall*)(void*, const CompartmentDesc*))ub::VT(owner, 0x98))(owner, &desc);
        if (part) ((void(__thiscall*)(void*, float, unsigned, int))ub::VT(part, 0x18))(part, (float)ub::kStockDt, 4, 0);
        ub::Log("physics: ground fog %s", part ? "at 62 Hz" : "using the original compartment, creation failed");
        return part;
    }
} g_fog;
bool GroundFog(const void* desc) {
    // NxFluidDesc built at 0xE86690. SPH or mixed, one-way CPU, gravity off,
    // static contact, zero floor friction and an explicit downward acceleration.
    const unsigned method = ub::At<unsigned>(desc, 0xB4);
    return (method == 1 || method == 4) && (ub::At<unsigned>(desc, 0x13C) & 0x16) == 2
        && (ub::At<unsigned>(desc, 0xB8) & 1) && ub::At<float>(desc, 0x94) == 0 && ub::At<float>(desc, 0x7C) < 0;
}
void* oCreateGlass;
void* __fastcall CreateGlass(void* scene, void* edx, void* desc) {
    BeforeChange(0);
    auto create = (void*(__fastcall*)(void*, void*, void*))oCreateGlass;
    if (!g_async || GetCurrentThreadId() != g_thread || !GroundFog(desc)) return create(scene, edx, desc);
    void*& original = ub::At<void*>(desc, 0x148);
    if (original) if (void* part = g_fog.For(scene)) {
        void* saved = original;
        original = part;
        void* fluid = create(scene, edx, desc);
        original = saved;
        if (fluid) return fluid;
        ub::Log("physics: ground fog creation failed, retrying in the original compartment");
    }
    return create(scene, edx, desc);
}
// In front of a function of the layer. Its arguments and ECX stay as they are.
#define CHANGE(name, kind) void* o##name; __declspec(naked) void name() { __asm { push ecx } __asm { mov ecx, kind } __asm { call BeforeChange } __asm { pop ecx } __asm { jmp dword ptr [o##name] } }
CHANGE(ReleaseGlass, 1) CHANGE(ChangeGlass, 2) CHANGE(CreateCloth, 3) CHANGE(ReleaseCloth, 4)
CHANGE(ChangeCloth, 5) CHANGE(CreateSoftBody, 6) CHANGE(ReleaseSoftBody, 7) CHANGE(ChangeSoftBody, 8) CHANGE(ChangeScene, 9)
#undef CHANGE
bool HookChanges(bool install) {
    // Preflight the complete set before modifying any site. HookFn checks again at installation.
    auto HookFn = [install](uintptr_t site, void* hook, void** old, const char* bytes, size_t n, const char* name) {
        return install ? ub::HookFn(site, hook, old, bytes, n, name) : ub::Same(site, bytes, n, name);
    };
    static const char room[] = "\x81\xEC\x04\x01\x00\x00";                    // sub esp, 0x104
    return HookFn(0x145E5D0, (void*)CreateGlass, &oCreateGlass, "\x6A\xFF\x68\xEE\x63\x9F\x01", 7, "create glass")
        && HookFn(0x145CF70, (void*)ReleaseGlass, &oReleaseGlass, room, 6, "release glass")
        && HookFn(0x14715E0, (void*)ChangeGlass, &oChangeGlass, room, 6, "change glass")
        && HookFn(0x145E700, (void*)CreateCloth, &oCreateCloth, "\x6A\xFF\x68\x2A\x64\x9F\x01", 7, "create cloth")
        && HookFn(0x145D090, (void*)ReleaseCloth, &oReleaseCloth, room, 6, "release cloth")
        && HookFn(0x146C520, (void*)ChangeCloth, &oChangeCloth, room, 6, "change cloth")
        && HookFn(0x145E830, (void*)CreateSoftBody, &oCreateSoftBody, "\x6A\xFF\x68\x66\x64\x9F\x01", 7, "create soft body")
        && HookFn(0x145D1D0, (void*)ReleaseSoftBody, &oReleaseSoftBody, room, 6, "release soft body")
        && HookFn(0x1468570, (void*)ChangeSoftBody, &oChangeSoftBody, room, 6, "change soft body")
        && HookFn(0x145C470, (void*)ChangeScene, &oChangeScene, room, 6, "change scene")
        && HookFn(0xAC2DA0, (void*)Start, (void**)&oStart, "\x83\xEC\x1C\x56\x57\x8B\xF9", 7, "physics step")
        && HookFn(0xABF610, (void*)Wait, (void**)&oWait, "\x56\x8B\xF1\x8B\x86\x60\x01\x00\x00", 9, "physics wait");
}

// What PhysX complains about, refused calls among it. The original writes it to a log that the finished game does not have. Every text once.
using Report_t = void(__fastcall*)(void*, void*, int, const char*, const char*, int); Report_t oReport;
void __fastcall Report(void* self, void* edx, int code, const char* message, const char* file, int line) {
    static volatile LONG seen[64]; LONG h = 5381; if (message) for (const char* c = message; *c; ++c) h = h*33 ^ *c;
    if (message) for (auto& s : seen) { const LONG was = InterlockedCompareExchange(&s, h, 0); if (was == h) break; if (!was) { ub::Log("PhysX says (%d): %.200s", code, message); break; } }
    oReport(self, edx, code, message, file, line);
}

// Moves a picture on by `t` seconds: the first three rows of m turn around `center`, everything shifts by the speed.
void MoveOn(float m[16], float center[3], const float speed[3], const float spin[3], float t) {
    const float w = std::sqrt(spin[0]*spin[0] + spin[1]*spin[1] + spin[2]*spin[2]), c = std::cos(w*t), s = std::sin(w*t);
    const float k[3] = { w > 1e-4f ? spin[0]/w : 0, w > 1e-4f ? spin[1]/w : 0, w > 1e-4f ? spin[2]/w : 1 };
    for (int i = 0; i < 3; ++i) m[12 + i] -= center[i];
    for (int r = 0; r < 4; ++r) {
        float* v = m + r*4; const float x = v[0], y = v[1], z = v[2], d = (k[0]*x + k[1]*y + k[2]*z) * (1 - c);
        v[0] = x*c + (k[1]*z - k[2]*y)*s + k[0]*d; v[1] = y*c + (k[2]*x - k[0]*z)*s + k[1]*d; v[2] = z*c + (k[0]*y - k[1]*x)*s + k[2]*d;
    }
    for (int i = 0; i < 3; ++i) { center[i] += speed[i]*t; m[12 + i] += center[i]; }
}
// AActor::SyncActorToRBPhysics(): runs for every loose object in every frame and takes its place and speed from PhysX.
using Sync_t = void(__fastcall*)(char*, void*); Sync_t oSync; int g_drawnAhead;
void __fastcall Sync(char* actor, void* edx) {
    oSync(actor, edx);
    if (g_owed <= 0 || ub::At<uint8_t>(actor, 0x68) != 10 || (ub::At<uint32_t>(actor, 0x3C) & 0x40)) return;       // PHYS_RigidBody, bDeleteMe
    char* c = ub::At<char*>(actor, 0x170);
    void* body = c ? ub::At<void*>(c, 0x12C) : nullptr;
    if (!body || !ub::At<void*>(body, 0x60)) return;                         // without a PhysX body the original leaves an old speed behind
    if (!ub::At<void*>(c, 0x58) || !(ub::At<uint32_t>(c, 0x50) & 1) || ((void*(__cdecl*)(void*))0x674620)(c)) return;   // attached, no skeleton
    void* scene = ub::At<void*>(c, 0x48); const float *speed = &ub::At<float>(actor, 0x100), *spin = &ub::At<float>(actor, 0x118);
    auto Square = [](const float* v) { return v[0]*v[0] + v[1]*v[1] + v[2]*v[2]; };
    if (!scene) return;
    const uintptr_t update = ub::VT(scene, 8);
    if (update != 0xBC3C70 && update != (uintptr_t)engine62::scene::Primitive) return;
    if (Square(speed) < 25 && Square(spin) < 0.01f) return;
    float *m = &ub::At<float>(c, 0x70), *center = &ub::At<float>(c, 0xCC), keepM[16], keepC[3]; memcpy(keepM, m, sizeof keepM); memcpy(keepC, center, sizeof keepC);
    MoveOn(m, center, speed, spin, std::min(g_owed, 0.034f));
    ((void(__fastcall*)(void*, void*, void*))update)(scene, nullptr, c);      // FScene::UpdatePrimitiveTransform: copies both for the render thread
    memcpy(m, keepM, sizeof keepM); memcpy(center, keepC, sizeof keepC);
    ub::At<uint32_t>(actor, 0x3C) |= 0x20000; ++g_drawnAhead;                  // bIsMoving: if it stops now, the engine sends the real place once more
}

void __cdecl BeforeInitScene() {
    g_fog = {};                                                             // a new scene can reuse the old address
    char* i = WorldInfo();
    if (!i) return;
    if (g_buffered) ub::At<uint32_t>(i, 0x1D0) |= 0x400000;                  // bSupportDoubleBufferedPhysics
}
__declspec(naked) void HookInitScene() {
    __asm {
        pushad
        call BeforeInitScene
        popad
        jmp dword ptr [oInitScene]
    }
}
void PreTick(float dt) {
    static Timing stock[5]; char* i = WorldInfo();
    static double said; double now = ub::Now();
    g_thread = GetCurrentThreadId();
    if (!g_called) g_skipped = false;                                        // no physics at all in the last frame
    g_called = false;
    if (now - said > 5 && g_finished) {
        char who[200] = ""; int k = 0; for (int c = 0; c < 10; ++c) if (g_changes[c]) k += sprintf_s(who + k, sizeof who - k, " %d:%d", c, g_changes[c]);
        ub::Log("physics: ended the effects early %d times for a change, %.1f ms in all, changes%s", g_finished, g_finishing * 1e3, who); g_finished = 0; g_finishing = 0; memset(g_changes, 0, sizeof g_changes);
    }
    if (now - said > 5) { if (g_steps) ub::Log("physics: %d steps, %d frames without one, main scene ready %.0f us after its start, %.0f us of that waiting, longest pause %.1f ms, %d rigid bodies drawn ahead, %d new pieces kept over a frame", g_steps, g_skips, (g_apart + g_waited) / g_steps * 1e6, g_waited / g_steps * 1e6, g_longest * 1e3, g_drawnAhead, g_kept); g_kept = 0; g_longest = 0; g_drawnAhead = 0; said = now; g_steps = g_skips = 0; g_apart = g_waited = 0; }
    if (!i) return;
    auto t = &ub::At<Timing>(i, kTimings);
    if (i != g_info) memcpy(stock, t, sizeof stock);
    // A long world update uses the original scene limits and particle
    // clock rather than translating it into four short effects steps.
    if (g_rate <= 0 || engine62::longStep()) memcpy(t, stock, sizeof stock);
    // WorldInfo still holds the previous delta. Engine62 routes this callback
    // through Simulate once per world step, including zero calls on idle pictures.
    if (!g_buffered && !engine62::longStep()) SetSteps(i, dt);
    if (i == g_info) return;
    g_info = i;
    char* scene = ub::At<char*>(ub::Global<char*>(0x1FFBCA4), 0x160);
    ub::Log("physics: %s, effects at %.0f Hz%s", scene && ub::At<int>(scene, 0x78) ? "effects computed beside the game thread" : "game thread waits for effects", g_rate, g_debris ? ", debris too" : "");
}
bool Early() {
    g_buffered = g_async = false;
    g_rate = ub::CfgFloat("Physics", "EffectsRate", 62);
    g_debris = ub::CfgBool("Physics", "DebrisAtEffectsRate", false);
    if (!ub::HookFn(0xAC4E30, (void*)HookInitScene, &oInitScene, "\x6A\xFF\x68\x1C\x83\x96\x01\x64\xA1", 9, "physics scene setup")) return false;
    if (ub::CfgBool("Physics", "EffectsOffGameThread", true)) {
        g_buffered = !ub::CfgBool("Harness", "RefuseChanges", false) && HookChanges(false) && HookChanges(true);
        if (!g_buffered) ub::Log("physics: safety hooks unavailable, using synchronous simulation");
    }
    g_async = g_buffered && ub::CfgBool("Physics", "NeverWaitForEffects", true);
    ub::HookSlot(0x1BF5CC8, 0, 0xABF9D0, (void*)Report, (void**)&oReport, "messages of PhysX");
    if (g_async && ub::CfgBool("Physics", "SmoothChunks", true)) ub::HookFn(0xEA3980, (void*)Sync, (void**)&oSync, "\x55\x8B\xEC\x83\xE4\xF0\x81\xEC\x94\x01\x00\x00", 12, "loose objects between steps");
    if (g_async && ub::CfgBool("Physics", "KeepNewPieces", true)) {
        ub::PatchCall(0x10AE81A, 0xE87C40, (void*)MeshSite, "waiting shards") && ub::PatchCall(0x10AE85B, 0xF8EB50, (void*)MeshTime, "time of waiting shards");
        ub::PatchCall(0x10AFB73, 0x10AE9E0, (void*)SpriteSite, "waiting sparks") && ub::PatchCall(0x10AFBA4, 0xF8EB50, (void*)SpriteTime, "time of waiting sparks")
            && ub::PatchCall(0x10D63B5, 0x10AEBA0, (void*)RemoveSpark, "order of waiting sparks");
    }
    if (ub::CfgBool("Physics", "BurstsOnce", true)) ub::HookFn(0xD58930, (void*)SetDetail, (void**)&oSetDetail, "\x51\x53\x8B\xD9\x8B\x8B\xBC\x01\x00\x00", 10, "bursts once");
    if (ub::CfgBool("Physics", "EffectsClock", true)) ub::HookFn(0xF8EDD0, (void*)Clock, (void**)&oClock, "\x83\xEC\x0C\x56\x8B\xF1\x8B\x0E", 8, "particle clock");
    return true;
}
} // namespace
static void Ready() { ub::RegisterMenuSetting("Physics", "EffectsRate", [](const char* v) { g_rate = (float)atof(v); }); }
UB_MODULE(effects, "EffectsPhysics", Early, Ready, PreTick, nullptr);
