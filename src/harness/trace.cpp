// Test runs only: writes every collision move of the player for a few ticks.  UNBOUND_Harness_Trace=<game seconds>  (needs Harness_Play)
#include "../core/core.h"
#include <cstdlib>
#include <intrin.h>

namespace {
using Move_t = int(__fastcall*)(void*, void*, char*, float*, void*, unsigned, char*);
Move_t oMove; double g_at; int g_left = -1; char* g_pawn;
int __fastcall Move(void* w, void* edx, char* a, float* d, void* rot, unsigned flags, char* hit) {
    if (g_left <= 0 || !g_pawn || a != g_pawn) return oMove(w, edx, a, d, rot, flags, hit);
    float x[3] = { ub::At<float>(a, 0xE8), ub::At<float>(a, 0xEC), ub::At<float>(a, 0xF0) }, q[3] = { d[0], d[1], d[2] };
    int r = oMove(w, edx, a, d, rot, flags, hit); float* n = (float*)(hit + 0x14);
    ub::Log("trace:   from %p ask %.4f %.4f %.4f  got %.4f %.4f %.4f  time %.3f normal %.2f %.2f %.2f", _ReturnAddress(), q[0], q[1], q[2],
            ub::At<float>(a, 0xE8) - x[0], ub::At<float>(a, 0xEC) - x[1], ub::At<float>(a, 0xF0) - x[2], ub::At<float>(hit, 0x20), n[0], n[1], n[2]);
    return r;
}
bool Early() {
    char v[32]; ub::CfgStr("Harness", "Trace", "", v, sizeof v); if (!v[0]) return true;
    g_at = atof(v); return ub::HookFn(0xC12050, (void*)Move, (void**)&oMove, "\x55\x8B\xEC\x83\xE4\xF0", 6, "trace moves");
}
} // namespace
namespace ub { void TraceTick(double t, void* pawn) {                      // called by play.cpp at the start of a tick
    if (!oMove) return; g_pawn = (char*)pawn; if (g_left < 0 && t >= g_at) g_left = 5; if (g_left > 0) { --g_left; float* v = &At<float>(pawn, 0x100); float* a = &At<float>(pawn, 0x10C); Log("trace: tick at %.4f speed %.2f %.2f %.2f accel %.1f %.1f x %.4f y %.4f", t, v[0], v[1], v[2], a[0], a[1], At<float>(pawn, 0xE8), At<float>(pawn, 0xEC)); }
} }
UB_MODULE(trace, "Trace", Early, nullptr, nullptr, nullptr);
