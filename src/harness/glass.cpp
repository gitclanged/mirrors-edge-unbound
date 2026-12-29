// Test runs only: drops debris on the spot where the player stands, so that running over lying pieces can be repeated exactly.
//   UNBOUND_Harness_Glass=<effects>,<seconds between them>   for example "6,0.3". Logs the effects of the level whose pieces are in PhysX.
//   UNBOUND_Harness_GlassKind=<part of the name of the effect>, default "Glass"
// Counts from the moment the level is ready (see start.h). Use it together with UNBOUND_Harness_Play and UNBOUND_Harness_DebrisWakeLog.
#include "../core/script.h"
#include "start.h"
#include <cstdio>
#include <cstring>

namespace {
constexpr int kLevels = 0x94;                    // ParticleEmitter.LODLevels
int g_left; float g_every = 0.3f; char g_kind[64]; void *g_effect, *g_spawn; float g_at[3]; double g_next; bool g_begun;
bool InPhysX(void* system) {
    void** emitters = ub::At<void**>(system, 0x4C);
    for (int e = 0; emitters && e < ub::At<int>(system, 0x50); ++e) if (void** levels = emitters[e] ? ub::At<void**>(emitters[e], kLevels) : nullptr; levels && ub::At<int>(emitters[e], kLevels + 4) > 0 && levels[0])
        if (void* type = ub::At<void*>(levels[0], 0x58); type && *(uintptr_t*)type == 0x1CA88C8) return true;
    return false;
}
void Look(void* o, void* cls) {
    if (!ub::IsA(o, cls) || !InPhysX(o)) return;
    char path[256]; ub::ObjectPath(o, path, sizeof path); ub::Log("glass: effect %s", path);
    if (!g_effect && strstr(path, g_kind)) g_effect = o;
}
bool Early() {
    char v[64]; ub::CfgStr("Harness", "Glass", "", v, sizeof v); if (!*v) return true;
    sscanf_s(v, "%d,%f", &g_left, &g_every); ub::CfgStr("Harness", "GlassKind", "Glass", g_kind, sizeof g_kind); return true;
}
void PostTick(float) {
    if (!g_left || !ub::LevelReady()) return;
    char* world = ub::Global<char*>(0x1FFBCA4); char* level = world ? ub::At<char*>(world, 0x50) : nullptr; char** actors = level ? ub::At<char**>(level, 0x3C) : nullptr;
    char* info = actors ? actors[0] : nullptr; void* pool = info ? ub::At<void*>(info, 0xD90) : nullptr; void* pawn = info ? ub::At<void*>(info, 0xCE4) : nullptr;
    static void* player = ub::FindObject("Class", "TdGame.TdPlayerPawn"); while (pawn && !ub::IsA(pawn, player)) pawn = ub::At<void*>(pawn, 0x1D0);
    if (!pool || !pawn) return;
    const double now = ub::At<float>(info, 0xC34);
    if (!g_begun) {
        g_begun = true; g_next = now + 2;                                    // the start of a race clears the level once more
        ub::EachObject(Look, ub::FindObject("Class", "Engine.ParticleSystem")); g_spawn = ub::FindObject("Function", "Engine.EmitterPool.SpawnEmitter");
        if (!g_effect || !g_spawn) { ub::Log("glass: no effect with '%s' in PhysX in this level", g_kind); g_left = 0; return; }
    }
    if (now < g_next) return;
    static bool placed; if (!placed) { placed = true; memcpy(g_at, (char*)pawn + 0xE8, 12); }
    g_next += g_every; --g_left;
    struct { void* effect; float at[3]; int turn[3]; void* to; void* made; int rest[8]; } call{ g_effect, { g_at[0], g_at[1], g_at[2] + 40 }, { 0, g_left * 9000, 0 } };
    if (ub::At<WORD>(g_spawn, 0xA4) != offsetof(decltype(call), made)) { ub::Log("glass: unknown call"); g_left = 0; return; }
    ((void(__thiscall*)(void*, void*, void*, void*))ub::VT(pool, 0xF4))(pool, g_spawn, &call, nullptr);
    ub::Log("glass: dropped at %.0f %.0f %.0f", g_at[0], g_at[1], g_at[2]);
}
}
UB_MODULE(harnessGlass, "HarnessGlass", Early, nullptr, nullptr, PostTick);
