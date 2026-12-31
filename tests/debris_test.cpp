// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Offline tests for src/phys/debris.cpp: verifies lifetime stretching, curve-time remapping,
// smooth end-of-life shrink, cap eviction ordering, resting-piece hysteresis, direct quaternion
// transforms, rate-independent box spin, and debris-vs-effect classification across 31..3968 Hz.
#include "../src/phys/debris.cpp"
#include "game_image.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace ub {
ModuleReg::ModuleReg(Module*) {}
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { return true; }
void Log(const char*, ...) {}
float CfgFloat(const char*, const char*, float def) { return def; }
int CfgInt(const char*, const char*, int def) { return def; }
bool CfgBool(const char*, const char*, bool def) { return def; }
bool RegisterMenuSetting(const char*, const char*, void (*)(const char*)) { return true; }
double Now() { return 0; }
void* FindObject(const char*, const char*) { return nullptr; }
bool IsA(const void*, const void*) { return false; }
} // namespace ub

static int g_checks = 0, g_fails = 0;

static void Check(const char* what, double hz, double got, double want, double tol) {
    ++g_checks;
    bool ok = std::fabs(got - want) <= tol;
    if (!ok) {
        ++g_fails;
        printf("FAIL %-42s %6.0f Hz  got %10.5f  want %10.5f (tol %.5f)\n", what, hz, got, want, tol);
    }
}

static void CheckBool(const char* what, bool got, bool want) {
    ++g_checks;
    if (got != want) {
        ++g_fails;
        printf("FAIL %-42s got %s  want %s\n", what, got ? "true" : "false", want ? "true" : "false");
    }
}

// Reference UE3 FQuat -> FRotator -> FMatrix roundtrip (0x4814E0 -> 0x116F0A0 -> 0x4A0D70).
static void StockRotRoundtrip(const float q[4], float out9[9]) {
    float m[9];
    QuatToScaledBasis(q, 1.0f, 1.0f, 1.0f, m);
    constexpr double kRadToUU = 32768.0 / 3.14159265358979323846;
    constexpr double kUUToRad = 3.14159265358979323846 / 32768.0;
    int yaw = (int)std::lround(std::atan2((double)m[1], (double)m[0]) * kRadToUU);
    int pitch = (int)std::lround(std::atan2((double)m[2], std::hypot((double)m[0], (double)m[1])) * kRadToUU);
    double sp = std::sin(pitch * kUUToRad), cp = std::cos(pitch * kUUToRad);
    double sy = std::sin(yaw * kUUToRad), cy = std::cos(yaw * kUUToRad);
    double t4 = -sy, t5 = cy, t6 = 0.0; // roll=0 Y-axis
    int roll = (int)std::lround(std::atan2(t4 * m[6] + t5 * m[7] + t6 * m[8],
                                           t4 * m[3] + t5 * m[4] + t6 * m[5]) * kRadToUU);
    double sr = std::sin(roll * kUUToRad), cr = std::cos(roll * kUUToRad);
    out9[0] = (float)(cy * cp);
    out9[1] = (float)(cp * sy);
    out9[2] = (float)(sp);
    out9[3] = (float)(cy * sp * sr - cr * sy);
    out9[4] = (float)(sy * sp * sr + cy * cr);
    out9[5] = (float)(-cp * sr);
    out9[6] = (float)(-(cy * cr * sp + sy * sr));
    out9[7] = (float)(cy * sr - cr * sy * sp);
    out9[8] = (float)(cp * cr);
}

// A piece flying at constant speed, seen at several frame rates while its position arrives 62 times a second.
void Gliding(double hz) {
    float from[3] = {}, to[3] = {}, now[3] = {}; double at = 0, next = kRefDt, worst = 0, best = 1e9, behind = 0; float len = kRefDt; float last = 0;
    for (int i = 1; i < (int)hz; ++i) {
        double t = i / hz;
        if (t >= next) {
            glide::Move<3>(from, to, glide::Share(t - at, len), from);
            while (next + kRefDt <= t) next += kRefDt;
            to[0] = (float)(next * 600); len = (float)kRefDt; at = t; next += kRefDt;
        }
        glide::Move<3>(from, to, glide::Share(t - at, len), now);
        if (t > 0.3) { worst = std::max(worst, (double)(now[0] - last) * hz); best = std::min(best, (double)(now[0] - last) * hz); behind = std::max(behind, t - now[0] / 600); }
        last = now[0];
    }
    if (hz > 400) { Check("gliding, fastest frame", hz, worst, 600, 60); Check("gliding, slowest frame", hz, best, 600, 60); }
    Check("gliding, never far behind", hz, behind < 2.2 / 62 + 1 / hz, 1, 0);
}

// Run the engine's real ID registration, render FIFO, packet remap and removal. Only the fluid and GPU are stand-ins.
namespace {
struct Fluid {
    void** vt;
    void* sys;
};
struct Sim { float position[3], velocity[3]; int id, pad; };
struct Id { void* set; uint16_t render, sim; };
int __fastcall AcceptTwo(Fluid* f, void*, ParticleData* data, int append) {
    CHECK(!append && *data->count == 3 && data->positionStride == 12 && data->velocityStride == 12);
    CHECK(data->life && data->lifeStride == 4 && data->life[1] == 10000);
    auto& n = ub::At<int>(f->sys, 0x30);
    for (int j = 0; j < 2; ++j) {
        Sim& sim = ub::At<Sim*>(f->sys, 8)[n++];
        sim.id = ub::At<int*>(f->sys, 0x24)[j] = 9 - j * 3;
        memcpy(sim.position, data->position + j*3, 12);
        memcpy(sim.velocity, data->velocity + j*3, 12);
        for (float v : sim.velocity) CHECK(v == 0);
    }
    return ub::At<int>(f->sys, 0x34) = 2;
}
float draws[3][12];
float* __fastcall Buffer(void* render, void*, int capacity) {
    CHECK(ub::At<int>(render, 0x14) == 3 && capacity >= 3);
    memset(draws, 0, sizeof draws);
    return draws[0];
}
struct Bone { void** vt; float at[3], velocity[3]; };
bool __fastcall Dynamic(Bone*, void*) { return true; }
float* __fastcall Transform(Bone* b, void*, float* m) {
    std::fill_n(m, 12, 0.f); m[0] = m[4] = m[8] = 1;
    memcpy(m + 9, b->at, 12);
    return m;
}
float* __fastcall Velocity(Bone* b, void*, float* v) { memcpy(v, b->velocity, 12); return v; }
void FallingPawn() {
    // A stationary root and moving limb. Exercise the real engine's transform and velocity conversion.
    char wi[0xD00]{}, pawn[0x400]{}, mesh[0x240]{}, inst[0x60]{}, body[0x70]{};
    void* vt[60]{};
    vt[0x24/4] = (void*)Transform; vt[0x74/4] = (void*)Dynamic; vt[0xE8/4] = (void*)Velocity;
    Bone bone{vt, {1, 2, .4f}, {0, 0, -3}};
    void* b = body;
    ub::At<void*>(wi, 0xCE4) = pawn; ub::At<void*>(pawn, 0x364) = mesh;
    ub::At<void*>(mesh, 0x22C) = inst; ub::At<void*>(inst, 0x44) = &b;
    ub::At<int>(inst, 0x48) = 1; ub::At<void*>(body, 0x60) = &bone;
    Movers movers; movers.Gather(wi, .02f);
    CHECK(movers.count == 1 && movers.paths[0].start[0] == 50 && movers.paths[0].start[2] == 20);
    CHECK(std::fabs(movers.paths[0].delta[2] + 6) < .0001f);
    bone.velocity[2] = 0; movers.count = 0; movers.Gather(wi, .02f);
    CHECK(!movers.count);
}
// Exercise the detour at both real call instructions, stopping at the return address.
// Give each actor register a different value. Only the force application itself is a stand-in.
__declspec(naked) void __fastcall CallForce(void*, uintptr_t, void*, const wake::WindBox*) {
    __asm {
        push esi
        push ebx
        mov esi, 1234h
        mov ebx, 5678h
        push dword ptr [esp+16]
        push dword ptr [esp+16]
        jmp edx
    }
}
__declspec(naked) void EndForce() {
    __asm {
        pop ebx
        pop esi
        ret 8
    }
}
void *receivedSystem, *receivedForce;
const wake::WindBox* receivedBox;
void __fastcall ReceiveForce(void* sys, void*, void* force, const wake::WindBox* box) {
    receivedSystem = sys; receivedForce = force; receivedBox = box;
}
void WindHook() {
    CHECK(!memcmp((void*)0xEA738D, "\x8B\xF1", 2) && !memcmp((void*)0xEA8282, "\x8B\xD9", 2));
    for (uintptr_t site : {0xEA77BE,0xEA889E}) {
        CHECK(site+5+*(int*)(site+1) == 0xF8EEC0);
        game::Call(site, (void*)FluidForce);
        game::Jump(site+5, (void*)EndForce);
    }
    CHECK(0xF8EEF4+*(int*)0xF8EEF0 == 0xE84A50);
    game::Call(0xF8EEEF, (void*)ReceiveForce);
    oFluidForce = (void*)0xF8EEC0;
    char manager[0x20]{}, asset[0x94]{}, system{}, force{};
    void* u = asset;
    ub::At<void*>(manager, 0x14) = &u; ub::At<int>(manager, 0x18) = 1;
    ub::At<void*>(asset, 0x90) = &system;
    wake::WindBox box{{0,1,2},{3,4,5},1};
    CallForce(manager, 0xEA77BE, &force, &box);
    CHECK(receivedSystem == &system && receivedForce == &force && receivedBox == &box);
    CHECK(g_wind.count == 1 && g_wind.zones[0].actor == (void*)0x1234);
    box.lo[0] = -2;
    CallForce(manager, 0xEA889E, &force, &box);
    CHECK(g_wind.count == 2 && g_wind.zones[1].actor == (void*)0x5678);
    CHECK(g_wind.zones[0].box.lo[0] == 0 && g_wind.zones[1].box.lo[0] == -2);
    box.valid = 0;
    CallForce(manager, 0xEA77BE, manager, &box);
    CHECK(receivedForce == manager && g_wind.zones[0].box.lo[0] == 0);
    ub::Global<void*>(0x1FFBCA4) = nullptr;
    PreTick(kRefDt); CHECK(!g_wind.count);
    std::puts("wind detour: both actor keys, original manager and arguments, world unload passed");
}
void WakeRoundTrip(bool wind) {
    game::Load();
    g_wakeStats = {}; g_nextProbe = g_reported = 0; g_wakeDt = 0; g_budget = {};
    FallingPawn();
    CHECK(!memcmp((void*)0x10D0660, "\x51\x56\x8B\xF1\x83\x7E\x1C\x00", 8));
    game::Jump(0x10D0660, (void*)Buffer);
    CHECK(*(int*)0x10AD26E + 0x10AD272 == 0x10AD0B0);
    game::Call(0x10AD26D, (void*)HookRemoveParticleRaw);
    oRemoveParticleRaw = (RemoveParticleRawFn)0x10AD0B0;
    oAddParticle = (AddParticleFn)0x10ACFC0;
    alignas(16) char world[0x180]{}, level[0x50]{}, wi[0xE10]{}, sys[0xA0]{}, set[0x50]{}, asset[0xA0]{};
    alignas(16) char render[0x40]{}, emitter[0x180]{}, lod[0x90]{}, td[0x90]{};
    void *w = wi, *em = emitter, *u = asset, *s = set;
    ub::Global<void*>(0x1FFBCA4) = world; ub::Global<int>(0x2027FD8) = 1;
    ub::At<void*>(world, 0x50) = level; ub::At<void*>(level, 0x3C) = &w;
    PreTick(kRefDt);
    ub::At<void*>(render, 8) = &em; ub::At<int>(render, 12) = 1;
    ub::At<void*>(em, 0x10) = lod; ub::At<int>(em, 0x140) = 1;
    ub::At<void*>(asset, 0x90) = sys; ub::At<int>(asset, 0x3C) = 12; ub::At<int>(asset, 0x88) = 1;
    ub::At<void*>(sys, 0x54) = u; ub::At<void*>(sys, 0x74) = &s; ub::At<int>(sys, 0x78) = 1;
    Sim sim[12]{}; Id ids[12]{}; int created[12]{}, deleted[24]{}; float normals[36];
    std::fill_n(normals, 36, 1.f);
    ub::At<void*>(sys, 8) = sim; ub::At<void*>(sys, 0xC) = ids; ub::At<void*>(sys, 0x1C) = deleted;
    ub::At<void*>(sys, 0x20) = normals; ub::At<void*>(sys, 0x24) = created;
    ub::At<int>(sys, 0x30) = 1; ub::At<int>(sys, 0x34) = 2;
    void* vt[6]{}; vt[5] = (void*)AcceptTwo;
    Fluid fluid{vt, sys};
    uintptr_t wrapper[] = {0x1D71EF4, 0, 0};
    ub::At<void*>(sys, 0) = wrapper;
    ((void*(__fastcall*)(void*, void*, int, void*, void*))0x10AD490)(set, nullptr, 0x40, td+0x70, &u);
    ub::At<uintptr_t>(set, 0) = kVtblSetMesh; ub::At<void*>(set, 0x40) = td; ub::At<void*>(set, 0x44) = render;
    auto& st = *GetOrCreateSetState(set);
    st.isDebris = st.classified = g_wakes = g_wakeLog = true;
    float t[3][12]{};
    for (int j = 0; j < 3; ++j) {
        WakePose pose{ {0, 0, .6f, .8f}, {1.25f+j, -2, .5f}, 0 };
        t[j][0] = 50.f*(j+1); t[j][1] = 20; t[j][2] = 3;
        QuatToScaledBasis(pose.q, pose.scale[0], pose.scale[1], pose.scale[2], t[j]+3);
        st.laid.push_back({ 17.f+j, 60 }); st.poses.push_back(pose); st.positions.Push(t[j]); ++g_sleepers;
        st.laidFull.insert(st.laidFull.end(), t[j], t[j]+12);
    }
    st.laidDrawn = st.laidFull;
    st.laidBox = {{30, 0, -17}, {170, 40, 23}};
    auto draw = [&](float dt) { MeshSetUpdate(set, nullptr, dt, 4, 1); };
    draw(0); CHECK(!memcmp(draws, t, sizeof t));
    int indices[] = {0,2,1};
    CHECK(!ReturnToFluid(st, sys, indices, 3, (FluidAdd)0xE85D70));  // missing fluid, stale count
    CHECK(st.laid.size() == 3 && !ub::At<int>(set, 0x10));
    wrapper[2] = (uintptr_t)&fluid;
    alignas(16) char scene[0x90]{}, manager[0x60]{}, vertical[0x40]{}, cylinder[0x1D0]{}, pawns[2][0x400]{};
    ub::At<void*>(world, 0x160) = scene; ub::At<void*>(scene, 0x74) = manager;
    ub::At<void*>(wi, 0xDF0) = vertical; ub::At<int>(wi, 0xDF4) = 1;
    ub::At<void*>(manager, 0x14) = &u; ub::At<int>(manager, 0x18) = 1;
    ub::At<int>(sys, 0x38) = -1;
    ub::At<void*>(wi, 0xCE4) = pawns[0]; ub::At<void*>(pawns[0], 0x1D0) = pawns[1];
    ub::At<float>(cylinder, 0x1BC) = 90; ub::At<float>(cylinder, 0x1C0) = 45;
    for (int j = 0; j < 2; ++j) {
        ub::At<void*>(pawns[j], 0x368) = cylinder; ub::At<int>(pawns[j], 0x2B8) = 100;
        ub::At<float>(pawns[j], 0xE8) = t[j*2][0]; ub::At<float>(pawns[j], 0xEC) = 20;
        ub::At<float>(pawns[j], 0xF0) = 93;
    }
    auto submit = [&] { SubmitWakes(manager, nullptr); };
    ub::At<int>(asset, 0x54) = 5;
    g_wakeDt = kRefDt; submit(); CHECK(!g_wakeDt && st.laid.size() == 3);  // both standing
    for (auto& pawn : pawns) ub::At<float>(pawn, 0x104) = 200;
    ub::At<int>(asset, 0x54) = 4;
    g_wakeDt = kRefDt; submit(); CHECK(!g_wakeDt && st.laid.size() == 3);  // dynamic collisions off
    wake::WindBox box{{40,10,-1},{160,30,9},1};
    if (wind) {
        ub::At<void*>(wi, 0xCE4) = nullptr; // no movers, dynamic collisions remain off
        RememberWind(manager, wi, &box);
    } else ub::At<int>(asset, 0x54) = 5;
    draw(0); submit(); CHECK(!g_wakeDt && st.laid.size() == 3);
    draw(kRefDt);
    ub::At<int>(scene, 0x7C) = 1; submit(); CHECK(g_wakeDt > 0 && st.laid.size() == 3);
    ub::At<int>(scene, 0x7C) = 0; submit(); submit();
    CHECK(!g_wakeDt && g_wakeStats.total == 2 && g_wakeStats.most == 2);
    CHECK(st.laid.size() == 1 && st.positions.count == 1 && st.woken == 2 && g_wakeActive == 2);
    CHECK(ids[9].set == set && ids[9].render == 0 && ids[9].sim == 1 && ids[6].render == 1 && ids[6].sim == 2);
    MeshParticle* p = ub::At<MeshParticle*>(set, 8);
    CHECK(p[0].id == 9 && p[1].id == 6 && p[0].heap && p[1].heap && p[0].sim == 1);
    CHECK(!p[0].omega[0] && !p[0].omega[1] && !p[0].omega[2] && p[1].scale[1] == -2);
    CHECK(normals[2] == 1 && normals[3] == 0 && normals[8] == 0 && normals[9] == 1);
    CHECK(st.slots[0].resting && st.slots[0].hasCached && !st.slots[0].still && !memcmp(st.slots[0].from, t[0], 48));
    CHECK(!memcmp(draws, t, sizeof t));                         // existing image untouched
    if (wind) {
        CHECK(g_wakeStats.wind == 2 && st.slots[0].windWake && st.slots[1].windWake);
        auto pending = [&] {
            wake::Nearest q(wake::kBatch); Movers none;
            FindWakes(manager, none, q);
            return q.count;
        };
        CHECK(pending() == 1);                                 // third refused, still eligible
        for (int i = 0; i < 120; ++i) draw(kRefDt);
        CHECK(st.woken == 2);
        sim[1].velocity[0] = .001f;                            // well below the usual rest speed
        for (int i = 0; i < 10; ++i) { sim[1].position[0] += kRefDt*.001f; draw(kRefDt); }
        CHECK(st.woken == 1 && st.laid.size() == 2 && pending() == 1);
        sim[1].velocity[0] = 0;
        sim[1].position[0] += .0001f; draw(kRefDt);            // displacement even though speed reads zero
        CHECK(st.woken == 1);
        draw(kRefDt);
        CHECK(!st.woken && !g_wakeActive && st.laid.size() == 3 && pending() == 1);
        st.laid[0].left = g_fadeSeconds;                        // the refused one is fading
        CHECK(!pending() && st.windChecked == g_wind.revision);
        g_wind.Expire(1); CHECK(!pending());
        RememberWind(manager, wi, &box); CHECK(pending() == 2);
        char next[0xE10]{}; w = next;
        PreTick(kRefDt); CHECK(!g_wind.count && !pending());
        FreeSetState(st); ((SetDtorFn)0x10AD5D0)(set, nullptr);
        std::puts("wind only: partial return, slow slide, still trial, re-lay, pulse and world change passed");
        return;
    }
    CHECK(!g_wakeStats.wind && !st.slots[0].windWake);
    for (float dt : {0.f, kRefDt, 0.f}) {
        draw(dt);
        CHECK(!memcmp(draws[0], t[0], 48) && !memcmp(draws[1], t[2], 48) && !memcmp(draws[2], t[1], 48));
    }
    std::swap(sim[1], sim[2]);
    int packet[9]{}; packet[6] = 1; packet[7] = 2; int info[4]{};
    ub::At<void*>(sys, 0x2C) = packet; ub::At<void*>(sys, 0x5C) = info;
    ub::At<int>(sys, 0x3C) = ub::At<int>(sys, 0x68) = 1;
    ((void(__fastcall*)(void*, void*))0xE846F0)(sys, nullptr);
    CHECK(p[0].sim == 2 && p[1].sim == 1 && ids[9].sim == 2 && ids[6].sim == 1);
    st.slots[0].still = .61f;
    sim[1].velocity[0] = 2; sim[1].position[0] += .2f;
    draw(kRefDt);
    CHECK(deleted[0] == 9 && !ids[9].set && ids[6].render == 0 && p[0].id == 6);
    CHECK(g_wakeActive == 1 && g_sleepers == 2 && st.woken == 1 && st.laid.size() == 2);
    CHECK(std::fabs(st.laid[1].left - (17 - 3*kRefDt)) < .0001f);
    CHECK(std::fabs(st.laid[1].total - 60) < .0001f);
    CHECK(!memcmp(draws[0], t[2], 48) && !memcmp(draws[1], t[1], 48) && !memcmp(draws[2], t[0], 48));
    CHECK(!st.slots[0].resting && st.slots[0].moving && std::fabs(st.flatTransforms[0] - 160) < .001f);
    CHECK(g_nextProbe == 2 && std::fabs(g_probes[1].last[0] - 160) < .001f);
    CHECK(!g_popped && !g_poppedLying);
    FreeSetState(st);
    CHECK(!g_wakeActive && !g_sleepers);
    ((SetDtorFn)0x10AD5D0)(set, nullptr);
    std::puts("wake round trip through engine ID map, FIFO, draw, packet reorder and lay-down passed");
}
}

#include "fail_alloc.h"
static void __fastcall RemoveLast(void* set, void*, int, void*) { --ub::At<int>(set, 0x10); }
// A restart takes lying and flying pieces with it, inside and outside PhysX, and nothing that is broken afterwards.
static int g_rows;
static int __fastcall DeathRow(void*, void*, int) { return ++g_rows; }
static void Restart() {
    game::Jump(0x10AD160, (void*)DeathRow);
    alignas(8) char solid[0x50]{}, smoke[0x50]{};
    char pieces[3][0x40]{}, puffs[2][0x40]{};
    for (auto& p : pieces) ub::At<float>(p, 0x08) = .1f, ub::At<float>(p, 0x0C) = .25f;
    ub::At<float>(pieces[2], 0x0C) = 1.5f;                                    // this one is leaving anyway
    for (auto& p : puffs) ub::At<float>(p, 0x08) = .1f, ub::At<float>(p, 0x0C) = .25f;
    ub::At<void*>(solid, 0x08) = pieces; ub::At<int>(solid, 0x04) = 0x40; ub::At<int>(solid, 0x10) = 3;
    ub::At<void*>(smoke, 0x08) = puffs;  ub::At<int>(smoke, 0x04) = 0x40; ub::At<int>(smoke, 0x10) = 2;
    auto& a = *GetOrCreateSetState(solid); auto& b = *GetOrCreateSetState(smoke);
    a.isMesh = a.isDebris = true; b.isDebris = false;
    a.laid.resize(5); a.laidFull.resize(60); a.laidDrawn.resize(60);
    g_clear = 0; ClearPieces();
    Check("no restart, all stay", 0, a.laid.size() == 5 && !g_rows, 1, 0);
    oReload = [](void*, void*) -> void { Check("asked for before the level goes", 0, g_clear, 1, 0); };
    HookReload(nullptr, nullptr);
    g_stepped = 1; EnforceDebrisCap(); ClearPieces();
    Check("lying pieces gone", 0, a.laid.empty() && a.laidFull.empty() && a.laidDrawn.empty() && a.dirty, 1, 0);
    Check("flying pieces at their end", 0, g_rows == 2 && ub::At<float>(pieces[0], 0x0C) == kLastMoment && ub::At<float>(pieces[2], 0x0C) == 1.5f, 1, 0);
    Check("smoke stays", 0, ub::At<float>(puffs[0], 0x0C), .25, 0);
    ClearPieces(); Check("only once", 0, g_rows, 2, 0);
    EnforceDebrisCap(); Check("until an effects step has passed", 0, g_clear, 2, 0);
    g_stepped = 1; EnforceDebrisCap(); Check("then new pieces stay", 0, g_clear, 0, 0);
    g_clear = 1; ClearPieces(); EnforceDebrisCap(); Check("no effects step yet", 0, g_clear, 2, 0);
    g_cleared -= 1; EnforceDebrisCap(); Check("effects physics off: over after half a second", 0, g_clear, 0, 0);
    FreeSetState(a); FreeSetState(b);
}
static void FogGlide() {
    alignas(4) char set[0x48]{}, em[0x140]{}, td[0x58]{}, ps[0x94]{}, data[2][0x40]{};
    uint16_t indices[] = {1, 0};
    ub::At<uintptr_t>(set, 0) = kVtblSetSprite;
    ub::At<int>(set, 0x10) = 2;
    ub::At<void*>(set, 0x44) = em;
    ub::At<void*>(em, 0x138) = td;
    ub::At<void*>(td, 0x54) = ps;
    ub::At<unsigned>(ps, 0x54) = 0x47;
    ub::At<float>(ps, 0x68) = -10;
    ub::At<uint8_t>(ps, 0x6C) = 2;
    ub::At<void*>(em, 0x30) = data;
    ub::At<uint16_t*>(em, 0x34) = indices;
    ub::At<int>(em, 0xC0) = sizeof data[0];
    oSpriteUpdate = [](void*, void*, float) {};
    float& pos = ub::At<float>(data, 0x10);
    for (int hz : {144, 500, 1000, 2000}) {
        // The second sprite moves once. Positive manager dt keeps coming
        // while the solver still reports the very same destination.
        auto update = [&](double t, float x) {
            ub::Shared().glideClock = t;
            pos = x;
            SpriteSetUpdate(set, nullptr, 1.f / hz);
        };
        update(0, 0);
        update(1, 10);
        for (int i = 1; i < hz / 62; ++i) {
            update(1 + double(i) / hz, 10);
            Check("fog still between results", hz, pos, 10 * glide::Share(double(i) / hz, kRefDt), .0001);
        }
        update(2, 10);
        Check("fog reaches the resting point", hz, pos, 10, .0001);
        FreeSetState(*FindSetState(set));
    }
    ub::Shared().glideClock = g_stepped = 0;
}
int main() {
    FogGlide();
    // A failed growth leaves an uncached tail. Swapping it into a cached slot
    // must discard the old occupant, including its drawn pose and sleep state.
    for (int i : {0, 1}) {
        alignas(4) char set[0x50]{};
        auto& st = *GetOrCreateSetState(set);
        CHECK(EnsureSetCapacity(st, 1));
        auto& slot = st.slots[3];
        slot.hasCached = slot.resting = 1;
        slot.from[0] = st.flatTransforms[36] = 42;
        ub::At<int>(set,0x10) = st.capacity + 1;
        fault::after = i;
        CHECK(!EnsureSetCapacity(st, st.capacity + 1));
        fault::after = -1;
        auto saved = oRemoveParticleRaw;
        oRemoveParticleRaw = RemoveLast;
        HookRemoveParticleRaw(set,nullptr,3,nullptr);
        oRemoveParticleRaw = saved;
        Check("uncached tail replaces cached particle", i,
              ub::At<int>(set,0x10) == st.capacity && !slot.hasCached && !slot.resting &&
              !slot.from[0] && !st.flatTransforms[36] && st.dirty, 1, 0);
        FreeSetState(st);
    }
    for (int i : {0, 1}) {
        DebrisSetState st{};
        CHECK(EnsureSetCapacity(st, 1));
        const int before = fault::live, cap = st.capacity;
        const auto old = st.slots;
        st.flatTransforms[0] = 42;
        fault::after = i;
        bool refused = false;
        try { refused = !EnsureSetCapacity(st, cap + 1); } catch (...) {}
        fault::after = -1;
        Check("growth rolls back both arrays", i, refused && st.slots == old && st.capacity == cap &&
              st.flatTransforms[0] == 42 && fault::live == before, 1, 0);
        delete[] st.slots; delete[] st.flatTransforms;
    }
    Check("loose window piece", 0, IsLoosePiece("S_FX_Pieces_BigPlateGlassPiece03_Glass_01", "SmallPieces"), 1, 0); Check("loose splinters", 0, IsLoosePiece("", "TinyPieces") && IsLoosePiece("", "Shards_Dup_Dup"), 1, 0);
    Check("smoke is no piece", 0, IsLoosePiece("S_FX_Smoke_ACSmoke_04", "8") || IsLoosePiece("", "SpawnChips") || IsLoosePiece("S_PX_Pieces_Spark_03", ""), 0, 0);
    Check("loose piece shrinks at its end", 0, FadeScale(.2f, kLooseFade, 2.0f), .5, .01);
    const double rates[] = { 31, 62, 124, 496, 992, 3968 };
    for (double hz : { 62.0, 144.0, 240.0, 496.0, 700.0, 992.0, 3968.0 }) Gliding(hz);
    { float a[3] = { 1, 2, 3 }, b[3] = { 5, 6, 7 }, o[3]; glide::Move<3>(a, b, 0, o); Check("glide start", 0, o[1], 2, 0); glide::Move<3>(a, b, 1, o); Check("glide end", 0, o[2], 7, 0); }
    Check("limit leaves fresh pieces", 0, MayLeaveEarly(1.9f, 1/8.0f, 4), 0, 0); Check("limit takes added time", 0, MayLeaveEarly(2.1f, 1/8.0f, 4), 1, 0); Check("limit at stock lifetime", 0, MayLeaveEarly(1.0f, 1/2.0f, 1), 0, 0);
    // Lying pieces: full size until the last seconds, then gone, and the others keep their own places.
    for (double hz : { 31.0, 62.0, 496.0 }) {
        DebrisSetState st{}; g_fadeSeconds = 3; float t[12] = { 1, 2, 3, 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        for (int i = 0; i < 3; ++i) { t[0] = (float)i; st.laid.push_back({ 10.0f + 10*i, 10.0f + 10*i }); st.laidFull.insert(st.laidFull.end(), t, t + 12); st.laidDrawn.insert(st.laidDrawn.end(), t, t + 12); }
        for (int i = 0; i < (int)(6*hz); ++i) AgeLaid(st, (float)(1/hz));
        Check("lying, full size", hz, st.laidDrawn[3], 1, 1e-6);
        for (int i = 0; i < (int)(2.5*hz); ++i) AgeLaid(st, (float)(1/hz));
        Check("lying, half gone", hz, st.laidDrawn[3], 0.5, 0.03); Check("lying, keeps its place", hz, st.laidDrawn[0], 0, 0);
        for (int i = 0; i < (int)(2*hz); ++i) AgeLaid(st, (float)(1/hz));
        Check("first one gone", hz, (double)st.laid.size(), 2, 0); Check("last one took its place", hz, st.laidDrawn[0], 2, 0); Check("the other stays", hz, st.laidDrawn[12], 1, 0);
    }
    // Where the player looks: along +X from 100,0,0 with 90 degrees on a 2560x1440 picture.
    { Sight e; float at[3] = { 100, 0, 0 }; int turn[3] = {}; float p[3] = { 1100, 0, 0 }, side[3] = { 1100, 990, 0 }, out[3] = { 1100, 1100, 0 }, back[3] = { -900, 0, 0 }, high[3] = { 1100, 0, 600 }, far_[3] = { 60100, 0, 0 };
      Check("no camera, nothing seen", 0, e.Sees(p, 10), 0, 0); e.Set(at, turn, 90, 2560, 1440);
      Check("20 pixels wide at 20 m", 0, e.Size(p, 10), 25.6, .01); Check("near the edge", 0, e.Size(side, 10) > 0, 1, 0); Check("beside the picture", 0, e.Size(out, 10), 0, 0); Check("margin around it", 0, e.Sees(out, 10), 1, 0);
      Check("behind", 0, e.Size(back, 10), 0, 0); Check("above the picture", 0, e.Size(high, 10), 0, 0); Check("tiny in the distance", 0, e.Sees(far_, 10), 0, 0);
      float x, y; e.Place(side, x, y); Check("right is right", 0, x, .99, .001); int left[3] = { 0, -16384, 0 }, up[3] = { 16384, 0, 0 }; float l[3] = { 100, -1000, 0 }, u[3] = { 100, 0, 1000 };
      e.Set(at, left, 90, 2560, 1440); Check("turned left", 0, e.Size(l, 10) > 20, 1, 0); e.Set(at, up, 90, 2560, 1440); Check("looking up", 0, e.Size(u, 10) > 20, 1, 0); e.Set(at, turn, 90, 2560, 1440);
      Check("unseen goes before seen", 0, e.Spare(back, 10) > e.Spare(p, 10), 1, 0); Check("farther unseen goes first", 0, e.Spare(far_, 10) > e.Spare(back, 10), 1, 0); Check("small goes before large", 0, e.Spare(p, 5) > e.Spare(p, 10), 1, 0); }
    Check("full until our fade", 0, FullUntil(1, 8, 2, true, .75f), 1, 0); Check("full until the asset shrinks it", 0, FullUntil(1, 32, 8, false, .75f), 2, 1e-6);
    Check("falling far away", 0, FellFar(2, 100, 900), 1, 0); Check("falling nearby stays", 0, FellFar(2, 100, 100), 0, 0); Check("lying far away stays", 0, FellFar(9, 0, 900), 0, 0);
    Check("lies down after resting", 0, MayBeLaidDown(true, 0.7f), 1, 0); Check("not at the top of its flight", 0, MayBeLaidDown(false, 0.7f), 0, 0);
    Check("glide without a step", 0, glide::Share(5, 0), 1, 0); Check("glide at once", 0, glide::Share(0, kRefDt), 0, 0);

    // ---- 1. Lifetime stretching & stock parity at factor = 1
    Check("StretchedLifetime factor=1", 62, StretchedLifetime(2.5f, 1.0f), 2.5, 1e-6);
    Check("StretchedLifetime factor=4", 62, StretchedLifetime(2.5f, 4.0f), 10.0, 1e-6);
    Check("FadeScale fade=0 stock", 62, FadeScale(0.01f, 0.0f, 2.5f), 1.0, 1e-6);

    // ---- 2. CurveTime: stock speed at start, steady linger, moved end, rate-invariant
    {
        const float L0 = 2.0f, L = 8.0f, hold = 0.75f;
        // Exact stock identity at factor = 1
        for (float t = 0.0f; t <= L0 + 1e-4f; t += 0.25f) {
            Check("CurveTime factor=1 identity", 62, CurveTime(t, L0, L0, hold),
                  std::clamp(t / L0, 0.0f, 1.0f), 1e-6);
        }
        // Checkpoints across all 6 rates
        for (double hz : rates) {
            float dt = (float)(1.0 / hz);
            float invLife = 1.0f / L;
            float rel = 0.0f;
            auto stepTo = [&](double targetSec) {
                int steps = (int)std::lround(targetSec * hz);
                rel = 0.0f;
                for (int i = 0; i < steps; ++i) rel += invLife * dt;
                return rel * L;
            };
            // Start segment (t = 1.0s = 0.5 * L0): must equal exact stock tau = 0.50!
            float age1 = stepTo(1.0);
            Check("CurveTime start 1.0s (stock 0.5)", hz, CurveTime(age1, L0, L, hold), 0.50, 0.02);
            // Extended linger plateau (t = 4.0s and t = 7.0s): must hold tauHold = 0.75!
            Check("CurveTime linger 4.0s (hold 0.75)", hz, CurveTime(stepTo(4.0), L0, L, hold), 0.75, 1e-5);
            Check("CurveTime linger 7.0s (hold 0.75)", hz, CurveTime(stepTo(7.0), L0, L, hold), 0.75, 1e-5);
            // Moved end segment (t = 7.75s = L - 0.25s = L - 0.125*L0): must equal 0.875!
            Check("CurveTime moved end 7.75s (0.875)", hz, CurveTime(stepTo(7.75), L0, L, hold), 0.875, 0.02);
        }
    }

    // ---- 3. DetectCurvePlateau: assets with and without stock end-shrink curves
    {
        float constant1[17], popIn[17], tailShrink[17], earlyShrink[17];
        for (int i = 0; i < 17; ++i) {
            float t = i / 16.0f;
            constant1[i] = 1.0f;
            popIn[i] = (t < 0.125f) ? (t / 0.125f) : 1.0f;
            tailShrink[i] = (t <= 0.8125f) ? 1.0f : (1.0f - (t - 0.8125f) / 0.1875f);
            earlyShrink[i] = (t <= 0.5f) ? 1.0f : (1.0f - (t - 0.5f) / 0.5f);
        }
        Check("DetectCurvePlateau constant", 62, DetectCurvePlateau(constant1, 17), 0.75, 1e-6);
        Check("DetectCurvePlateau pop-in only", 62, DetectCurvePlateau(popIn, 17), 0.75, 1e-6);
        Check("DetectCurvePlateau tail shrink", 62, DetectCurvePlateau(tailShrink, 17), 0.8125, 1e-4);
        Check("DetectCurvePlateau early shrink", 62, DetectCurvePlateau(earlyShrink, 17), 0.50, 1e-4);
    }

    // ---- 4. FadeScale smooth shrink over final DebrisFade seconds (identical at all 6 rates)
    {
        const float L = 8.0f, fade = 1.0f;
        // 62 Hz stock-clock reference at t = 7.0, 7.5, 7.75, 8.0 s
        Check("FadeScale at 7.0s (start)", 62, FadeScale(1.0f, fade, L), 1.0, 1e-6);
        Check("FadeScale at 7.5s (mid=0.5)", 62, FadeScale(0.5f, fade, L), 0.5, 1e-6);
        Check("FadeScale at 7.75s (0.15625)", 62, FadeScale(0.25f, fade, L), 0.15625, 1e-6);
        Check("FadeScale at 8.0s (end=0)", 62, FadeScale(0.0f, fade, L), 0.0, 1e-6);
        // Short lifetime clamp: L = 0.6s, fade = 1.0s -> effFade = 0.3s, full size at birth
        Check("FadeScale short life at birth", 62, FadeScale(0.6f, fade, 0.6f), 1.0, 1e-6);
        Check("FadeScale short life at half", 62, FadeScale(0.3f, fade, 0.6f), 1.0, 1e-6);
        Check("FadeScale short life at 0.15s left", 62, FadeScale(0.15f, fade, 0.6f), 0.5, 1e-6);

        // Rate-independence simulation across 31..3968 Hz
        for (double hz : rates) {
            float dt = (float)(1.0 / hz), invLife = 1.0f / L;
            int nMid = (int)std::lround(7.5 * hz);
            float rel = 0.0f;
            for (int i = 0; i < nMid; ++i) rel += invLife * dt;
            float rem = (1.0f - rel) * L;
            Check("FadeScale 7.5s across rates", hz, FadeScale(rem, fade, L), 0.5, 0.025);
        }
    }

    // ---- 5. EvictionScore & EvictRelativeTime: oldest & farthest fade first, zero pop
    {
        // Same distance -> older scores strictly higher
        CheckBool("Evict older > younger (same dist)",
                  EvictionScore(6.0f, 100.0f * 100.0f) > EvictionScore(2.0f, 100.0f * 100.0f), true);
        // Same age -> farther scores strictly higher
        CheckBool("Evict farther > nearer (same age)",
                  EvictionScore(3.0f, 2000.0f * 2000.0f) > EvictionScore(3.0f, 200.0f * 200.0f), true);
        // EvictRelativeTime starts FadeScale continuously at 1.0 (zero visual snap)
        float invLife = 1.0f / 8.0f;
        float evRel = EvictRelativeTime(0.25f, invLife, 1.0f);
        float evRem = (1.0f - evRel) / invLife;
        Check("EvictRelativeTime rem == 1.0s", 62, evRem, 1.0, 1e-5);
        Check("EvictRelativeTime continuous scale", 62, FadeScale(evRem, 1.0f, 8.0f), 1.0, 1e-6);

        // Multi-rate smooth eviction simulation: evicted piece finishes in exact 1.0s
        // (allow 0.002s for float32 cumulative addition rounding across 3,968 ticks near 1.0f)
        for (double hz : rates) {
            float dt = (float)(1.0 / hz);
            float rel = EvictRelativeTime(0.25f, invLife, 1.0f);
            double elapsed = 0.0;
            while (rel <= 1.0f && elapsed < 2.0) {
                rel += invLife * dt;
                elapsed += dt;
            }
            Check("Evicted fade duration == 1.0s", hz, elapsed, 1.0, 1.0 / hz + 0.002);
        }

        // Multi-particle cap eviction simulation: 200 pieces, cap 50 -> 150 oldest/farthest fade first
        struct SimShard { float rel; float invLife; float dist; bool inDeathRow; };
        for (double hz : rates) {
            std::vector<SimShard> shards;
            shards.reserve(200);
            for (int i = 0; i < 200; ++i) {
                float age = (i % 10) * 0.6f;          // 0.0 .. 5.4 s
                float dist = (float)(i / 10) * 200.0f; // 0 .. 3800 UU
                shards.push_back({ age / 8.0f, 1.0f / 8.0f, dist, false });
            }
            std::vector<int> idx(200);
            for (int i = 0; i < 200; ++i) idx[i] = i;
            std::nth_element(idx.begin(), idx.begin() + 150, idx.end(), [&](int a, int b) {
                return EvictionScore(shards[a].rel / shards[a].invLife, shards[a].dist * shards[a].dist) >
                       EvictionScore(shards[b].rel / shards[b].invLife, shards[b].dist * shards[b].dist);
            });
            float minEvictedScore = FLT_MAX, maxKeptScore = -FLT_MAX;
            for (int k = 0; k < 150; ++k) {
                auto& s = shards[idx[k]];
                minEvictedScore = std::min(minEvictedScore, EvictionScore(s.rel / s.invLife, s.dist * s.dist));
                s.rel = EvictRelativeTime(s.rel, s.invLife, 1.0f);
                s.inDeathRow = true;
            }
            for (int k = 150; k < 200; ++k) {
                auto& s = shards[idx[k]];
                maxKeptScore = std::max(maxKeptScore, EvictionScore(s.rel / s.invLife, s.dist * s.dist));
            }
            CheckBool("Cap evicts strictly oldest/farthest", minEvictedScore >= maxKeptScore - 1e-5f, true);
            // Step 1.05 s: all 150 evicted pieces finish fading, all 50 kept pieces stay alive
            float dt = (float)(1.0 / hz);
            int steps = (int)std::lround(1.05 * hz);
            for (int st = 0; st < steps; ++st) {
                for (auto& s : shards) s.rel += s.invLife * dt;
            }
            int alive = 0;
            for (const auto& s : shards) if (s.rel <= 1.0f) ++alive;
            Check("Cap leaves exact 50 kept pieces", hz, alive, 50.0, 0.0);
        }
    }

    // ---- 6. StepRestState: time-based sleep/wake hysteresis across 31..3968 Hz
    {
        for (double hz : rates) {
            float dt = (float)(1.0 / hz);
            bool resting = false;
            float timer = 0.0f;
            double elapsed = 0.0;
            while (!resting && elapsed < 1.0) {
                StepRestState(resting, timer, 0.01f, 0.01f, true, dt);
                elapsed += dt;
            }
            Check("Rest entry time == 0.25s", hz, elapsed, kRestDelaySec, 1.0 / hz + 1e-4);
            // Sub-wake jitter must NOT wake a resting shard
            StepRestState(resting, timer, 0.09f, 0.09f, true, dt);
            CheckBool("Rest resists sub-wake jitter", resting, true);
            // Impulse >= kWakeVelSq MUST wake immediately
            StepRestState(resting, timer, 0.20f, 0.0f, true, dt);
            CheckBool("Rest wakes on impulse", resting, false);
        }
    }

    // ---- 7. Direct QuatToScaledBasis vs UE3 FQuat->FRotator->FMatrix, and QuatFromUnitXToDir
    {
        uint32_t rng = 0x12345678u;
        auto nextF = [&]() {
            rng = rng * 1664525u + 1013904223u;
            return (float)((int32_t)rng) * (1.0f / 2147483648.0f);
        };
        float maxErr = 0.0f;
        for (int t = 0; t < 50; ++t) {
            float q[4] = { nextF(), nextF(), nextF(), nextF() };
            float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            for (int c = 0; c < 4; ++c) q[c] /= n;
            float direct[9], stock[9];
            QuatToScaledBasis(q, 1.0f, 1.0f, 1.0f, direct);
            StockRotRoundtrip(q, stock);
            for (int k = 0; k < 9; ++k) maxErr = std::max(maxErr, std::fabs(direct[k] - stock[k]));
        }
        Check("QuatToScaledBasis vs FRotator RT", 62, maxErr, 0.0, 0.001);

        // Velocity quaternion maps (1,0,0) -> normalized velocity (including antiparallel)
        const float dirs[][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 3, -4, 5 } };
        for (const auto& d : dirs) {
            float q[4], m[9];
            QuatFromUnitXToDir(d, q);
            QuatToScaledBasis(q, 1.0f, 1.0f, 1.0f, m);
            float inv = 1.0f / std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            Check("QuatFromUnitXToDir X", 62, m[0], d[0] * inv, 1e-5);
            Check("QuatFromUnitXToDir Y", 62, m[1], d[1] * inv, 1e-5);
            Check("QuatFromUnitXToDir Z", 62, m[2], d[2] * inv, 1e-5);
        }
    }

    // ---- 8. BoxSpinStep rate independence across 31..3968 Hz (matches 62 Hz stock)
    {
        // Shard tilted 45 deg on a flat floor (vel = 0, normal = (0,0,1)), settling over 10/62 s
        auto simBox = [](double hz, int stockTicks) {
            float dt = (float)(1.0 / hz);
            int n = (int)std::lround(stockTicks * hz / 62.0);
            double angle = 0.7853981633974483; // 45 deg
            const float omega[3] = { 0.0f, 0.0f, 0.0f };
            for (int i = 0; i < n; ++i) {
                float s = (float)std::sin(angle);
                float cap = 0.5f;
                float corr[3] = { std::min(s, cap), 0.0f, 0.0f };
                float dAngle = (hz == 62.0 && stockTicks < 0) ? 0.0f : BoxSpinStep(corr, omega, s, dt);
                angle = std::max(0.0, angle - dAngle);
            }
            return angle;
        };
        // Exact stock 62 Hz discrete simulation
        double stockAngle = 0.7853981633974483;
        for (int i = 0; i < 6; ++i) {
            double s = std::sin(stockAngle);
            double step = std::min(s, 0.5);
            if (step > 0.001) stockAngle = std::max(0.0, stockAngle - step);
        }
        for (double hz : rates) {
            Check("BoxSpinStep 45deg @ 6/62s", hz, simBox(hz, 6), stockAngle, 0.005);
        }
    }

    // ---- 9. Debris vs non-debris classification
    {
        // Positive physics debris cases
        CheckBool("MeshPhysX glass shard", ClassifyMeshPhysX(true, 1, true, false, 0.0f, "SM_GlassShard_01", "GlassShards"), true);
        CheckBool("MeshPhysX wood splinter", ClassifyMeshPhysX(true, 1, true, false, 0.0f, "SM_WoodSplinter", "WoodDebris"), true);
        CheckBool("MeshPhysX plaster chunk", ClassifyMeshPhysX(true, 1, true, false, 0.0f, "SM_PlasterChunk", "Plaster"), true);
        CheckBool("MeshPhysX paper sheet", ClassifyMeshPhysX(true, 1, true, false, 0.0f, "SM_OfficePaper", "Papers"), true);
        // The numbers are those of the levels: litter in the wind 760 and 800, torn cloth 600, leaves shot off a bush 500, glass that slides -400.
        CheckBool("Wind keeps its litter", ClassifyMeshPhysX(true, 1, true, false, 760.0f, "S_FlyingLitter_14", "PaperSpawn"), false);
        CheckBool("Wind keeps its leaves", ClassifyMeshPhysX(true, 1, true, false, 760.0f, "S_PX_TreeLeaf_Gray_01", "Leaves"), false);
        CheckBool("Torn cloth stays debris", ClassifyMeshPhysX(true, 1, true, false, 600.0f, "S_ClothShrapnel_Gray_01", "BigPieces"), true);
        CheckBool("Leaves of a bush stay debris", ClassifyMeshPhysX(true, 1, true, false, 500.0f, "S_PX_TreeLeaf_01", "Shards"), true);
        CheckBool("Sliding glass stays debris", ClassifyMeshPhysX(true, 1, true, false, -400.0f, "S_FX_Pieces_GlassPiece_01", "Big"), true);
        CheckBool("MeshPhysX cloth bit", ClassifyMeshPhysX(true, 1, true, false, 0.0f, "SM_ClothBit", "ClothDebris"), true);
        CheckBool("SpritePhysX glass chips", ClassifySpritePhysX(1, true, false, 0.0f, "GlassChips", "M_GlassShard"), true);
        CheckBool("CpuMesh TdCollision glass", ClassifyCpuMesh(true, true, false, 0, "SM_GlassShard", "Glass"), true);
        CheckBool("CpuMesh freeze debris", ClassifyCpuMesh(true, false, true, 1, "SM_WoodBit", "Debris"), true);

        // Negative cases: NEVER stretch smoke, muzzle flashes, sparks, blood, water, gameplay
        CheckBool("Reject MeshPhysX SPH water", ClassifyMeshPhysX(true, 0, true, false, 0.0f, "SM_Drop", "Water"), false);
        CheckBool("Reject MeshPhysX no-grav", ClassifyMeshPhysX(true, 1, true, true, 0.0f, "SM_Bit", "Floating"), false);
        CheckBool("Reject MeshPhysX no-coll", ClassifyMeshPhysX(true, 1, false, false, 0.0f, "SM_Bit", "NoColl"), false);
        CheckBool("Reject MeshPhysX blood", ClassifyMeshPhysX(true, 1, true, false, 0.0f, "SM_BloodBlob", "Blood"), false);
        CheckBool("Reject SpritePhysX smoke", ClassifySpritePhysX(1, true, false, 0.0f, "SmokePuff", "M_Smoke"), false);
        CheckBool("Reject SpritePhysX sparks", ClassifySpritePhysX(1, true, false, 0.0f, "Sparks", "M_Spark"), false);
        CheckBool("Reject SpritePhysX muzzle", ClassifySpritePhysX(1, true, false, 0.0f, "MuzzleFlash", "M_Muzzle"), false);
        CheckBool("Reject SpritePhysX blood", ClassifySpritePhysX(1, true, false, 0.0f, "BloodSpray", "M_Blood"), false);
        CheckBool("Reject SpritePhysX water", ClassifySpritePhysX(0, true, false, 0.0f, "WaterSplash", "M_Water"), false);
        CheckBool("Reject SpritePhysX rising", ClassifySpritePhysX(1, true, false, 5.0f, "GlassDust", "M_Glass"), false);
        CheckBool("Reject SpritePhysX generic", ClassifySpritePhysX(1, true, false, 0.0f, "Emitter0", "M_Generic"), false);
        CheckBool("Reject CpuMesh EPCC_Kill", ClassifyCpuMesh(true, false, true, 0, "SM_Spark", "Impact"), false);
        CheckBool("Reject CpuMesh no-coll", ClassifyCpuMesh(true, false, false, 0, "SM_Checkpoint", "UI"), false);
    }

    // ---- 10. Lying pieces, limits and memory used again
    Check("full size may lie", 0, FullSize(5, 12, 3, true, 0.75f, 0.75f), 1, 0); Check("already shrinking may not", 0, FullSize(0.9f, 12, 3, true, 0.75f, 0.75f), 0, 0);
    Check("shrinking by its own curve may not", 0, FullSize(5, 12, 3, false, 0.8f, 0.75f), 0, 0); Check("before that curve it may", 0, FullSize(5, 12, 3, false, 0.75f, 0.75f), 1, 0); Check("no fade", 0, FullSize(0.1f, 12, 0, true, 1, 0.75f), 1, 0);
    { int a = 500; for (int i = 0; i < 20; ++i) a = RaisedLimit(a, 4000); Check("limit does not grow", 0, a, 5024, 0); Check("larger one stays", 0, RaisedLimit(9000, 4000), 9000, 0); Check("0 stays 0", 0, RaisedLimit(0, 4000), 0, 0); Check("no limit", 0, RaisedLimit(500, 0), 16384, 0); Check("huge", 0, RaisedLimit(500, 1000000), 32767, 0); }
    Check("40 a step", 62, MayShrinkNow(kRefDt), 40, 0); Check("four steps at once", 15, MayShrinkNow(4*kRefDt), 160, 0); Check("never more than the list", 1, MayShrinkNow(1), 160, 0);
    { uint32_t f[3] = { 0x01, 0x81, 0x81 }; void* all[3] = { &f[0], &f[1], &f[2] }; auto running = [](void* e) { return Runs(*(uint32_t*)e); };       // as seen in the game: the first was only created in advance
      Check("keeper: never one that was not started", 0, Keeper(all, 3, &f[2], running) == &f[1], 1, 0); f[1] |= 0x4000; Check("keeper: not a sleeping one", 0, Keeper(all, 3, &f[2], running) == &f[2], 1, 0);
      f[0] = 0x81; Check("keeper: the first", 0, Keeper(all, 3, &f[2], running) == &f[0], 1, 0); f[0] = 1; f[2] = 0x4081; Check("keeper: none runs, so the one being updated", 0, Keeper(all, 3, &f[2], running) == &f[2], 1, 0); }
    { char e[6]; void* line[6]; for (int i = 0; i < 6; ++i) line[i] = &e[i]; auto keeps = [&](const void* c) { return c == &e[0] || c == &e[1] || c == &e[3]; };
      Protect(line, 6, keeps); void* want[6] = { &e[2], &e[4], &e[5], &e[0], &e[1], &e[3] }; Check("protected ones go last, all others keep their order", 0, !memcmp(line, want, sizeof line), 1, 0);
      Check("already in order", 0, Protect(line, 6, keeps), 0, 0); Check("none to protect", 0, Protect(line, 3, keeps), 0, 0); Check("all of them", 0, Protect(line + 3, 3, keeps), 0, 0); }
    { alignas(8) char em[0xD0] = {}; EmitterId a = IdOf(em); Check("same emitter", 0, a == IdOf(em), 1, 0); ub::At<int>(em, 0x04) = 7; Check("another one at its address", 0, a == IdOf(em), 0, 0); }
    { std::vector<uintptr_t> sets(kMaxDebrisSets + 1); bool ok = true;
      for (int i = 0; i < kMaxDebrisSets; ++i) { auto* st = GetOrCreateSetState(&sets[i]); ok &= st == &g_sets[i] && st->set == &sets[i]; }
      Check("every set has its place", 0, ok, 1, 0); Check("table full", 0, GetOrCreateSetState(&sets[kMaxDebrisSets]) == nullptr, 1, 0);
      g_sets[3].laid.push_back({ 1, 1 }); FreeSetState(g_sets[3]); Check("gone", 0, FindSetState(&sets[3]) == nullptr, 1, 0); auto* again = GetOrCreateSetState(&sets[3]); Check("new set at an old address starts empty", 0, again == &g_sets[3] && again->laid.empty(), 1, 0);
      for (int i = kMaxDebrisSets - 1; i >= 0; --i) FreeSetState(g_sets[i]); Check("table empty again", 0, g_setTop, 0, 0); }

    // Overlay counts only classified debris, including the separate list of lying pieces.
    {
        int mesh[5]{}, flat[5]{}, sparks[5]{};
        mesh[4] = 7; flat[4] = 3; sparks[4] = 99;
        auto* solid = GetOrCreateSetState(mesh);
        solid->isMesh = solid->isDebris = true;
        solid->laid.resize(4);
        GetOrCreateSetState(flat)->isDebris = true;
        GetOrCreateSetState(sparks)->isDebris = false;
        Check("disabled count unavailable", 0, ub::DebrisPieces(), -1, 0);
        debris_module.on = true;
        g_fracCount = 2;
        Check("solid + flat + lying + rigid", 0, ub::DebrisPieces(), 16, 0);
        solid->restingCount = 5;
        int flying, sprites;
        FlyingPieces(flying, sprites);
        Check("flying excludes resting, laid and environmental effects", 0, flying, 7, 0);
        Check("sprites include non-debris", 0, sprites, 102, 0);
        FreeSetState(*solid);
        Check("expired set gone", 0, ub::DebrisPieces(), 5, 0);
        FreeSetState(g_sets[1]); FreeSetState(g_sets[2]);
        g_fracCount = 0; debris_module.on = false;
    }
    WakeRoundTrip(false);
    WakeRoundTrip(true);
    WindHook();
    Restart();
    printf("debris: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails != 0;
}
