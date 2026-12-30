// Test runs only: drops debris on the spot where the player stands, so that running over lying pieces can be repeated exactly.
//   UNBOUND_Harness_Glass=<effects>,<seconds between them>   for example "6,0.3". Logs the effects of the level whose pieces are in PhysX.
//   UNBOUND_Harness_GlassKind=<part of the name of the effect>, default "Glass"
//   GlassAll=1: all effects with that part in turn. GlassAhead=<units>: that far in front of the player instead of at the feet. GlassAtOnce=<effects per tick>
//   With CheckFlyby=1, GlassAt=<game second>,<x>,<y>,<z> replays a known impact.
//   This keeps the test independent of the random length and pause of AI gunfire.
// Counts from the moment the level is ready (see start.h). Use it together with UNBOUND_Harness_Play and UNBOUND_Harness_DebrisWakeLog.
#include "../core/script.h"
#include "start.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
constexpr int kLevels = 0x94;                    // ParticleEmitter.LODLevels
int g_left; float g_every = 0.3f; char g_kind[64]; void *g_effect, *g_spawn; float g_at[3]; double g_next; bool g_begun;
bool g_replay; void* g_all[64]; int g_kinds, g_atOnce = 1; float g_ahead;
bool InPhysX(void* system) {
    void** emitters = ub::At<void**>(system, 0x4C);
    for (int e = 0; emitters && e < ub::At<int>(system, 0x50); ++e) if (void** levels = emitters[e] ? ub::At<void**>(emitters[e], kLevels) : nullptr; levels && ub::At<int>(emitters[e], kLevels + 4) > 0 && levels[0])
        if (void* type = ub::At<void*>(levels[0], 0x58); type && *(uintptr_t*)type == 0x1CA88C8) return true;
    return false;
}
void Look(void* o, void* cls) {
    if (!ub::IsA(o, cls) || !InPhysX(o)) return;
    char path[256]; ub::ObjectPath(o, path, sizeof path); ub::Log("glass: effect %s", path);
    if (!strstr(path, g_kind)) return;
    if (!g_effect) g_effect = o;
    if (g_kinds < 64) g_all[g_kinds++] = o;
}
bool Early() {
    char v[64]; ub::CfgStr("Harness", "Glass", "", v, sizeof v); if (!*v) return true;
    sscanf_s(v, "%d,%f", &g_left, &g_every);
    ub::CfgStr("Harness", "GlassKind", "Glass", g_kind, sizeof g_kind);
    g_ahead = ub::CfgFloat("Harness", "GlassAhead", 0); g_atOnce = std::max(1, ub::CfgInt("Harness", "GlassAtOnce", 1));
    ub::CfgStr("Harness", "GlassAt", "", v, sizeof v);
    if (*v) {
        g_replay = ub::CfgBool("Harness", "CheckFlyby", false) && g_left > 0 && g_left <= 1024 && g_every > 0 && std::isfinite(g_every)
            && sscanf_s(v, "%lf,%f,%f,%f", &g_next, g_at, g_at + 1, g_at + 2) == 4 && g_next >= 0 && std::isfinite(g_next)
            && std::isfinite(g_at[0]) && std::isfinite(g_at[1]) && std::isfinite(g_at[2]);
        if (!g_replay) { ub::Log("glass: invalid GlassAt or missing CheckFlyby"); g_left = 0; }
    }
    return true;
}
void PostTick(float) {
    if (!g_left || !ub::LevelReady(g_replay)) return;
    char* world = ub::Global<char*>(0x1FFBCA4); char* level = world ? ub::At<char*>(world, 0x50) : nullptr; char** actors = level ? ub::At<char**>(level, 0x3C) : nullptr;
    char* info = actors ? actors[0] : nullptr; void* pool = info ? ub::At<void*>(info, 0xD90) : nullptr; void* pawn = info ? ub::At<void*>(info, 0xCE4) : nullptr;
    static void* player = ub::FindObject("Class", "TdGame.TdPlayerPawn"); while (pawn && !ub::IsA(pawn, player)) pawn = ub::At<void*>(pawn, 0x1D0);
    if (!pool || !pawn) return;
    const double now = ub::At<float>(info, 0xC34);
    if (!g_begun) {
        g_begun = true;
        if (!g_replay) g_next = now + 2;                                    // the start of a race clears the level once more
        ub::EachObject(Look, ub::FindObject("Class", "Engine.ParticleSystem")); g_spawn = ub::FindObject("Function", "Engine.EmitterPool.SpawnEmitter");
        if (!ub::CfgBool("Harness", "GlassAll", false)) g_kinds = 0;
        if (!g_effect || !g_spawn) { ub::Log("glass: no effect with '%s' in PhysX in this level", g_kind); g_left = 0; return; }
    }
    if (now < g_next) return;
    static bool placed; if (!placed && !g_replay) { placed = true; memcpy(g_at, (char*)pawn + 0xE8, 12);
        const float a = ub::At<int>(pawn, 0xF8) * 9.58738e-5f; g_at[0] += g_ahead * std::cos(a); g_at[1] += g_ahead * std::sin(a); }   // Rotation.Yaw
    // A hitch can cross several replay times. Submit each request on the first
    // available tick. The original at-player tool still drops one per tick.
    do {
        g_next += g_every;
        for (int k = 0; k < (g_replay ? 1 : g_atOnce) && g_left > 0; ++k) {
        --g_left; if (g_kinds) g_effect = g_all[g_left % g_kinds];
        struct { void* effect; float at[3]; int turn[3]; void* to; void* made; int rest[8]; } call{ g_effect, { g_at[0], g_at[1], g_at[2] + (g_replay ? 0 : 40) }, { 0, g_left * 9000, 0 } };
        if (ub::At<WORD>(g_spawn, 0xA4) != offsetof(decltype(call), made)) { ub::Log("glass: unknown call"); g_left = 0; return; }
        ((void(__thiscall*)(void*, void*, void*, void*))ub::VT(pool, 0xF4))(pool, g_spawn, &call, nullptr);
        if (g_replay) ub::Log("glass: replay at %.5f, %.0f %.0f %.0f, %s", now, g_at[0], g_at[1], g_at[2], call.made ? "spawned" : "refused");
        else ub::Log("glass: dropped at %.0f %.0f %.0f", g_at[0], g_at[1], g_at[2]);
        }
    } while (g_replay && g_left > 0 && now >= g_next);
}
}
UB_MODULE(harnessGlass, "HarnessGlass", Early, nullptr, nullptr, PostTick);
