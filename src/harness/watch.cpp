// Test runs only: logs every character in the level on every tick, to find jumps, stalls and pose snaps by number.
//   UNBOUND_Harness_Watch=<csv file>
#include "../core/paths.h"
#include "../core/script.h"
#include <cmath>
#include <cstdio>
#include <vector>

namespace {
FILE* g_out; int oList = -1, oNext, oMesh, oLoc, oRot, oVel, oPhys, oMove, oYaw; bool g_dumped;
struct Last { void* pawn; std::vector<float> bones; };
Last g_last[32];

char* World() {
    char* w = ub::Global<char*>(0x1FFBCA4); if (!w) return nullptr;
    char* level = ub::At<char*>(w, 0x50); if (!level) return nullptr;
    char** actors = ub::At<char**>(level, 0x3C); return actors ? *actors : nullptr;
}
bool Early() {
    ub::paths::Path p; ub::paths::Diagnostic(p, "Watch");
    if (p[0] && (g_out = _wfopen(p, L"w"))) fprintf(g_out, "time,dt,pawn,x,y,z,vx,vy,vz,yaw,legyaw,physics,move,bones,maxbone,which,rootx,rooty,rootz,changed,failedlandings,drawnx,drawny,drawnz\n");
    return true;
}
// Largest movement of one bone inside the body since the last tick. Bones are 4x4 matrices or quaternion + position + scale.
float BoneStep(void* pawn, char* mesh, int& count, int& which, float* root, int& changed) {
    char* d = ub::At<char*>(mesh, 0x240); count = ub::At<int>(mesh, 0x244); which = -1; changed = 0;
    if (!d || count <= 0 || count > 400) { count = 0; return 0; }
    static int stride, off;
    if (!stride) { const float* f = (float*)d; stride = f[3] == 0 && f[7] == 0 && f[15] == 1 ? 64 : 32; off = stride == 64 ? 48 : 16; }
    if (!g_dumped) { g_dumped = true; const float* f = (float*)d; char l[1024]; int n = 0; for (int i = 0; i < 20; ++i) n += sprintf_s(l + n, sizeof l - n, "%.3f ", f[i]); ub::Log("watch: %d bones, %d bytes each: %s", count, stride, l); }
    Last* s = nullptr; for (auto& e : g_last) if (e.pawn == pawn) { s = &e; break; }
    if (!s) for (auto& e : g_last) if (!e.pawn) { s = &e; e.pawn = pawn; break; }
    if (!s) return 0;
    float best = 0; bool fresh = (int)s->bones.size() != count * 3;
    if (fresh) try { s->bones.assign(count * 3, 0); }
    catch (const std::exception&) { static ub::MemoryWarning low; low("bone trace"); return 0; }
    for (int i = 0; i < count; ++i) {
        const float* p = (float*)(d + i * stride + off); float* o = &s->bones[i * 3];
        float m = sqrtf((p[0] - o[0]) * (p[0] - o[0]) + (p[1] - o[1]) * (p[1] - o[1]) + (p[2] - o[2]) * (p[2] - o[2]));
        if (m > 0) ++changed;
        if (!fresh && m > best) { best = m; which = i; }
        o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; if (i == 0) { root[0] = p[0]; root[1] = p[1]; root[2] = p[2]; }
    }
    return best;
}
void Post(float) {
    if (!g_out) return;
    char* wi = World(); if (!wi) return;
    if (oList < 0) oList = ub::FieldOffset(ub::ClassOf(wi), "PawnList");
    char* p = oList > 0 ? ub::At<char*>(wi, oList) : nullptr; if (!p) return;
    if (!oNext) {
        void* c = ub::ClassOf(p); oNext = ub::FieldOffset(c, "NextPawn"); oMesh = ub::FieldOffset(c, "Mesh"); oLoc = ub::FieldOffset(c, "Location"); oRot = ub::FieldOffset(c, "Rotation"); oVel = ub::FieldOffset(c, "Velocity");
        oPhys = ub::FieldOffset(c, "Physics"); oMove = ub::FieldOffset(c, "MovementState"); oYaw = ub::FieldOffset(c, "LegRotation");
        ub::Log("watch: next %X mesh %X loc %X rot %X vel %X physics %X move %X legs %X", oNext, oMesh, oLoc, oRot, oVel, oPhys, oMove, oYaw);
    }
    float t = ub::At<float>(wi, 0xC34), dt = ub::At<float>(wi, 0xC40);
    for (int n = 0; p && n < 32; ++n, p = ub::At<char*>(p, oNext)) {
        float* l = &ub::At<float>(p, oLoc); float* v = &ub::At<float>(p, oVel); int count = 0, which = -1, changed = 0; float root[3]{}; char* m = ub::At<char*>(p, oMesh);
        float b = m ? BoneStep(p, m, count, which, root, changed) : 0;
        static int oL2W = ub::FieldOffset(ub::FindObject("Class", "Engine.PrimitiveComponent"), "LocalToWorld"); float none[3]{}; const float* o = m && oL2W > 0 ? &ub::At<float>(m, oL2W + 48) : none;   // where the body is drawn
        fprintf(g_out, "%.5f,%.6f,%p,%.3f,%.3f,%.3f,%.2f,%.2f,%.2f,%d,%d,%d,%d,%d,%.4f,%d,%.3f,%.3f,%.3f,%d,%d,%.3f,%.3f,%.3f\n", t, dt, (void*)p, l[0], l[1], l[2], v[0], v[1], v[2], ub::At<int>(p, oRot + 4), oYaw > 0 ? ub::At<int>(p, oYaw) : 0, ub::At<uint8_t>(p, oPhys), oMove > 0 ? ub::At<uint8_t>(p, oMove) : 0, count, b, which, root[0], root[1], root[2], changed, ub::At<int>(p, 0x3C0), o[0], o[1], o[2]);
    }
}
} // namespace
UB_MODULE(watch, "Watch", Early, nullptr, nullptr, Post);
