// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Real-binary offline test for src/rate/turning.cpp against MirrorsEdge.exe (1.0.1.0):
//   1. Moving enemy turning (0x1238C41..0x1238D47, 0x1234FE0, 0x12351E0, 0x1235300)
//   2. LegRotation (0x12BB730), TdSkelControlLazySpring (0x1223210), TdSkelControlRandom (0x1223560)
//   3. CrowdAgent height smoothing (0xFBEFD0 / 0xFBFF7E)
#include "game_image.h"
#include "../src/rate/turning.cpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" void _CIacos();

// ---- reversible patches into the loaded game image (same pattern as walk_test.cpp)
struct Patch { uintptr_t at; std::vector<uint8_t> stock, ours; };
static std::vector<Patch> g_patches;
static bool g_cfgSmoothTurning = true;

static uint8_t* Code(size_t n) {
    static uint8_t* room = (uint8_t*)VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    uint8_t* p = room; room += (n + 15) & ~15u; return p;
}
static void Note(uintptr_t at, const void* stock, size_t n) {
    const uint8_t* s = (const uint8_t*)stock;
    g_patches.push_back({ at, { s, s + n }, { (uint8_t*)at, (uint8_t*)at + n } });
}
static void Ours(bool on) {
    for (auto& p : g_patches) memcpy((void*)p.at, (on ? p.ours : p.stock).data(), p.stock.size());
}

namespace ub {
bool HookFn(uintptr_t at, void* to, void** original, const char* expect, size_t n, const char* what) {
    if (memcmp((void*)at, expect, n)) { printf("FAIL %s: other bytes at %X\n", what, (unsigned)at); exit(1); }
    uint8_t stock[16]; memcpy(stock, (void*)at, n);
    uint8_t* t = Code(n + 5); memcpy(t, stock, n); game::Jump((uintptr_t)t + n, (void*)(at + n));
    *original = t;
    memset((void*)at, 0x90, n); game::Jump(at, to);
    Note(at, stock, n);
    return true;
}
bool PatchBytes(uintptr_t at, const void* bytes, const void* expect, size_t n, const char* what) {
    if (memcmp((void*)at, expect, n)) { printf("FAIL %s: other bytes at %X\n", what, (unsigned)at); exit(1); }
    uint8_t stock[64]; memcpy(stock, (void*)at, n);
    memcpy((void*)at, bytes, n);
    Note(at, stock, n);
    return true;
}
bool CfgBool(const char*, const char* key, bool def) {
    if (!strcmp(key, "SmoothTurning")) return g_cfgSmoothTurning;
    return def;
}
void Log(const char*, ...) {}
ModuleReg::ModuleReg(Module*) {}
} // namespace ub

namespace {
using ub::At;
using turning::H;
using turning::Wrap16;

int g_checks, g_fails;
void CheckNear(const char* what, int hz, double got, double want, double tol) {
    ++g_checks;
    if (!(std::fabs(got - want) <= tol)) {
        ++g_fails;
        printf("FAIL %-42s %4d Hz: got %.4f want %.4f (tol %.4f)\n", what, hz, got, want, tol);
    }
}
void CheckTrue(const char* what, int hz, bool cond) {
    ++g_checks;
    if (!cond) {
        ++g_fails;
        printf("FAIL %-42s %4d Hz\n", what, hz);
    }
}

template <int N> struct alignas(16) Blob { char b[N]; };

// ---- engine stubs for real functions in MirrorsEdge.exe
static Blob<0xF00> g_bot, g_pawn;
static Blob<0x500> g_aiCtrl, g_ctrl;
static Blob<0xD00> g_worldInfo;
static Blob<0x200> g_world, g_mesh, g_move, g_floorActor;
static Blob<0x100> g_lazy, g_randCtrl;
static Blob<0x300> g_spawner, g_crowd;
static void* g_hashTable[16];
static void* g_floorTable[0x100];
static void* g_hashPtr = g_hashTable;
static void* g_activePawn = nullptr;

// Actor::MoveActor(0, NewRot) used at 0x1238CEE
static void __fastcall StubSetRotation(void* actor, void*, int pitch, int yaw, int roll) {
    At<int>(actor, 0xF4) = pitch;
    At<int>(actor, 0xF8) = yaw;
    At<int>(actor, 0xFC) = roll;
}

// Stubs for LazySpring (0x1223210) and Random (0x1223560)
static void* __cdecl StubCastTdPawn(void* p) { return p ? g_activePawn : nullptr; }
static void* __cdecl StubCastPawn(void* p) { return p ? g_activePawn : nullptr; }
static void* __cdecl StubCastBotPawn(void*) { return nullptr; }
static uint8_t __fastcall StubGetMove(void*, void*, int) { return 0; }
static void* __fastcall StubGetWorldInfo(void*, void*) { return &g_worldInfo; }
static uint8_t __fastcall StubHeavyWeapon(void*, void*) { return 0; }
static void __fastcall StubSkelBaseTick(void*, void*, float, void*) {}

// Stubs for CrowdAgent (0xFBEFD0)
struct Hit {
    Hit* next; void* actor; float loc[3], normal[3], time;
    int item; void *mat, *phys, *comp; char rest[0x18];
};
static_assert(sizeof(Hit) == 0x4C);
static double g_slope = 0.5;
static int g_conformTraces = 0, g_awareQueries = 0;

static void* __fastcall StubHashOverlap(void*, void*, void*, void*, void*, float) {
    ++g_awareQueries;
    return nullptr;
}
static void* __cdecl StubFindPath(float, void*) { return nullptr; }
static int __cdecl StubPathDir(float, void*) { return 0; }
static float __fastcall StubWorldTime(void*, void*) { return 0.0f; }
static void* __fastcall StubFloorNotVol(void*, void*) { return nullptr; }

static Hit* __fastcall StubMultiLineCheck(void*, void*, void*, const float* end, const float* start,
                                          const float*, unsigned, void*, void*) {
    ++g_conformTraces;
    static Hit hit;
    memset(&hit, 0, sizeof hit);
    hit.actor = &g_floorActor;
    hit.loc[0] = start[0];
    hit.loc[1] = start[1];
    hit.loc[2] = (float)(start[0] * g_slope);
    hit.normal[2] = 1.0f;
    hit.time = 0.5f;
    hit.item = -1;
    At<int>(&hit, 0x40) = -1;
    return &hit;
}
static int __fastcall StubMoveActor(void*, void*, void* actor, const float* delta, const int* rot, unsigned, void*) {
    for (int i = 0; i < 3; ++i) At<float>(actor, 0xE8 + 4 * i) += delta[i];
    if (rot) for (int i = 0; i < 3; ++i) At<int>(actor, 0xF4 + 4 * i) = rot[i];
    return 1;
}

// Trampoline to execute the real bot turning loop + MoveActor + ComputeAccel (0x1238C41..0x1238D47)
static const uintptr_t kTurnEntry = 0x1238C41;
static uintptr_t g_savedEsp;
static float g_lastDirUsed[3];
__declspec(naked) static void BotLoopExit() {
    __asm {
        // Capture the direction vector at [esp+10h] that was just passed to 0x1235300
        mov eax, [esp + 10h]
        mov [g_lastDirUsed], eax
        mov eax, [esp + 14h]
        mov [g_lastDirUsed + 4], eax
        mov eax, [esp + 18h]
        mov [g_lastDirUsed + 8], eax
        mov esp, [g_savedEsp]
        pop edi
        pop esi
        pop ebp
        pop ebx
        ret
    }
}
__declspec(naked) static void __cdecl RunRealBotTurn(void*, int, float, float) {
    __asm {
        push ebx
        push ebp
        push esi
        push edi
        mov [g_savedEsp], esp
        mov esi, [esp + 20]        // pawn
        mov ecx, [esp + 24]        // targetYaw
        mov edx, [esp + 28]        // rawDx
        mov eax, [esp + 32]        // rawDy
        sub esp, 40h
        mov [esp + 10h], edx
        mov [esp + 14h], eax
        mov dword ptr [esp + 18h], 0
        mov [esp + 30h], ecx
        jmp dword ptr [kTurnEntry]
    }
}

static unsigned g_serial = 100;
static void InitBot(void* p, int startYaw, int startSpeed, int maxSpeed = 25000) {
    memset(p, 0, sizeof(g_bot));
    At<unsigned>(p, 4) = ++g_serial;
    At<void*>(p, 0x28) = &g_world;
    At<uint64_t>(p, 0x2C) = 0x100000000ULL + g_serial;
    At<int>(p, 0xF8) = startYaw;
    double rad = startYaw * (turning::kTwoPi / 65536.0);
    At<float>(p, 0xD30) = (float)std::cos(rad);
    At<float>(p, 0xD34) = (float)std::sin(rad);
    At<int>(p, 0xD40) = startSpeed;
    At<int>(p, 0xD5C) = 25;       // DiffForMaxRotationSpeed
    At<int>(p, 0xD60) = maxSpeed; // MaxRotationSpeed
    At<int>(p, 0xD64) = 120000;   // MaxRotationAcceleration
    At<int>(p, 0xD68) = 5000;     // MinRotationAcceleration
    At<int>(p, 0xD6C) = 15000;    // RotationSpeedDiffForMaxAcceleration
    At<int>(p, 0xD70) = 6;        // TurnFrictionTweak
    At<float>(p, 0xD78) = 0.5f;   // WalkToRun
    At<float>(p, 0xD7C) = 0.5f;   // RunToWalk
    At<float>(p, 0xD80) = 0.3f;   // StandToWalk
    At<float>(p, 0xDC8) = 600.0f; // RunSpeed
    At<float>(p, 0xDCC) = 200.0f; // WalkSpeed
    memset(&g_aiCtrl, 0, sizeof g_aiCtrl);
    At<void*>(p, 0x91C) = &g_aiCtrl;
    At<void*>(p, 0x1CC) = &g_aiCtrl;
}

// ---- 1. Test moving enemy turning & sideways damping
struct BotRun { int yaw, speed, deltaRot, zeroFrames, rawDirFrames, ticks; };
static BotRun SimBotTurn(int startYaw, int targetYaw, int startSpeed, int maxSpeed, int hz, double seconds, bool ours) {
    Ours(ours);
    InitBot(&g_bot, startYaw, startSpeed, maxSpeed);
    const float dt = 1.0f / (float)hz;
    const int ticks = (int)std::lround(seconds * hz);
    const double tgtRad = targetYaw * (turning::kTwoPi / 65536.0);
    const float rawDx = (float)std::cos(tgtRad), rawDy = (float)std::sin(tgtRad);
    int zeroFrames = 0, rawDirFrames = 0;
    for (int i = 0; i < ticks; ++i) {
        turning::PreTick(dt);
        int before = Wrap16(At<int>(&g_bot, 0xF8));
        At<float>(&g_bot, 0xCFC) = dt;
        RunRealBotTurn(&g_bot, targetYaw, rawDx, rawDy);
        int after = Wrap16(At<int>(&g_bot, 0xF8));
        int gap = std::abs(Wrap16(targetYaw - before));
        int afterGap = std::abs(Wrap16(targetYaw - after));
        if (gap > 8) {
            if (after == before) ++zeroFrames;
            if (afterGap > 200 &&
                std::fabs(g_lastDirUsed[0] - rawDx) < 1e-5f && std::fabs(g_lastDirUsed[1] - rawDy) < 1e-5f)
                ++rawDirFrames;
        }
    }
    return { Wrap16(At<int>(&g_bot, 0xF8)), At<int>(&g_bot, 0xD40), At<int>(&g_bot, 0xCF8), zeroFrames, rawDirFrames, ticks };
}

static void TestEnemyTurning() {
    printf("\n=== 1. Moving enemy turning (0x1238C41..0x1238D47, 0x1234FE0, 0x12351E0, 0x1235300) ===\n");
    const int rates[] = { 30, 62, 144, 500, 1000, 2000 };

    // Verify shared constants were NOT modified
    Ours(true);
    CheckTrue("0x1C91E38 untouched", 62, At<uint32_t>((void*)0x1C91E38, 0) == 0x3B5A740Eu);
    CheckTrue("0x1D0524C untouched", 62, At<uint32_t>((void*)0x1D0524C, 0) == 0x3F7851ECu);
    CheckTrue("0x1D05250 untouched", 62, At<uint32_t>((void*)0x1D05250, 0) == 0x3D8F5C29u);
    CheckTrue("0x1D05254 untouched", 62, At<uint32_t>((void*)0x1D05254, 0) == 0x3D0F5C29u);

    struct Case { const char* name; int start, target, startSpd, maxSpd; double secs; bool checkZero; };
    const Case cases[] = {
        { "+90 deg (25k, 0.5s)",       0,  16384,      0, 25000, 0.5, false },
        { "-90 deg (25k, 0.5s)",       0, -16384,      0, 25000, 0.5, false },
        { "+90 steady (25k, 0.5s)",    0,  16384,  25000, 25000, 0.5, true  },
        { "small +2000 (25k, 0.5s)",   0,   2000,      0, 25000, 0.5, false },
        { "fast +165 deg (30k, 1.0s)", 0,  30000,      0, 30000, 1.0, false },
        { "reversal -25k->+90 (1.0s)", 0,  16384, -25000, 25000, 1.0, false },
        { "wrap 30000->-30000 (0.5s)", 30000, -30000, 0,  25000, 0.5, false },
    };

    for (const auto& c : cases) {
        BotRun ref = SimBotTurn(c.start, c.target, c.startSpd, c.maxSpd, 62, c.secs, false);
        int refTurn = Wrap16(ref.yaw - c.start);
        printf("  %s (ref 62Hz: yaw=%d, turn=%d, spd=%d, deltaRot=%d)\n",
               c.name, ref.yaw, refTurn, ref.speed, ref.deltaRot);
        for (int hz : rates) {
            BotRun st = SimBotTurn(c.start, c.target, c.startSpd, c.maxSpd, hz, c.secs, false);
            BotRun cu = SimBotTurn(c.start, c.target, c.startSpd, c.maxSpd, hz, c.secs, true);
            int cuTurn = Wrap16(cu.yaw - c.start);
            double err = refTurn ? (double)(cuTurn - refTurn) / std::abs(refTurn) * 100.0 : 0.0;
            printf("    %4d Hz  stock: yaw=%6d zero=%3d/%-4d rawDir=%3d | ours: yaw=%6d (%+5.2f%%) zero=%3d/%-4d rawDir=%3d dRot=%d\n",
                   hz, st.yaw, st.zeroFrames, st.ticks, st.rawDirFrames,
                   cu.yaw, err, cu.zeroFrames, cu.ticks, cu.rawDirFrames, cu.deltaRot);
            if (hz == 62) {
                CheckNear(c.name, hz, cu.yaw, ref.yaw, 0.0); // bit-for-bit at 62 Hz
            } else {
                CheckNear(c.name, hz, cuTurn, refTurn, std::fmax(20.0, std::abs(refTurn) * 0.01));
            }
            CheckTrue("no raw goal accel frames", hz, cu.rawDirFrames == 0);
            if (c.checkZero && hz >= 500) {
                CheckTrue("no skipped turn frames", hz, cu.zeroFrames == 0);
                CheckTrue("stock skipped >= 35%", hz, st.zeroFrames * 100 >= st.ticks * 35);
            }
        }
    }

    // End position exact after settling (2.0 s) across all 6 rates
    printf("  End position exact (0 -> 16384, 0 -> -16384, wrap 30000 -> -30000 after 2.0 s):\n");
    for (int tgt : { 16384, -16384 }) {
        for (int hz : rates) {
            BotRun cu = SimBotTurn(0, tgt, 0, 25000, hz, 2.0, true);
            CheckNear("bot end exact", hz, cu.yaw, tgt, 0.0);
        }
    }
    for (int hz : rates) {
        BotRun cu = SimBotTurn(30000, -30000, 0, 25000, hz, 2.0, true);
        CheckNear("bot wrap end exact", hz, cu.yaw, -30000, 0.0);
    }

    // Sideways velocity damping (0x1235300) integrated with walking physics (v' = v*(1 - 0.8*dt) + a*dt)
    printf("  Sideways velocity damping (0x1235300, T=0.5 s):\n");
    auto simSide = [](bool useMomentum, bool walking, int hz, bool ours) -> double {
        Ours(ours);
        InitBot(&g_bot, 0, 0);
        At<uint32_t>(&g_bot, 0x1E0) = walking ? 2u : 0u;
        At<uint32_t>(&g_aiCtrl, 0x310) = useMomentum ? 2u : 0u;
        At<float>(&g_bot, 0x100) = 150.0f; // forward velocity (<= WalkSpeed 200)
        At<float>(&g_bot, 0x104) = 200.0f; // sideways velocity
        const float dir[3] = { 1.0f, 0.0f, 0.0f };
        const float dt = 1.0f / (float)hz;
        const int ticks = (int)std::lround(0.5 * hz);
        for (int i = 0; i < ticks; ++i) {
            At<float>(&g_bot, 0xCFC) = dt;
            ((void(__fastcall*)(void*, void*, const float*))0x1235300)(&g_bot, nullptr, dir);
            // Walking CalcVelocity step: v += (accel - 0.8*v)*dt
            for (int k = 0; k < 2; ++k) {
                float v = At<float>(&g_bot, 0x100 + 4 * k);
                float a = At<float>(&g_bot, 0x10C + 4 * k);
                At<float>(&g_bot, 0x100 + 4 * k) = v + (a - 0.8f * v) * dt;
            }
        }
        return At<float>(&g_bot, 0x104);
    };
    for (bool mom : { true, false }) {
        double ref = simSide(mom, true, 62, false);
        printf("    bUseMomentum=%d (k=%s) ref 62Hz: vSide=%.4f\n", mom ? 1 : 0, mom ? "0.035" : "0.070", ref);
        for (int hz : rates) {
            double st = simSide(mom, true, hz, false);
            double cu = simSide(mom, true, hz, true);
            double err = (cu / ref - 1.0) * 100.0;
            printf("      %4d Hz  stock=%9.4f  ours=%9.4f (%+5.2f%%)\n", hz, st, cu, err);
            CheckNear(mom ? "sideways 0.035" : "sideways 0.070", hz, cu, ref, hz == 62 ? 0.0 : ref * 0.01);
        }
    }
    // Running branch (bIsWalking == 0) must still keep factor 1.0
    {
        Ours(true);
        InitBot(&g_bot, 0, 0);
        At<uint32_t>(&g_bot, 0x1E0) = 0u; // running
        At<float>(&g_bot, 0x100) = 500.0f;
        At<float>(&g_bot, 0x104) = 200.0f;
        At<float>(&g_bot, 0xCFC) = 1.0f / 500.0f;
        const float dir[3] = { 1.0f, 0.0f, 0.0f };
        ((void(__fastcall*)(void*, void*, const float*))0x1235300)(&g_bot, nullptr, dir);
        CheckNear("sideways running 1.0", 500, At<float>(&g_bot, 0x110), -200.0 * 500.0, 1.0);
    }
}

// ---- 2a. LegRotation (0x12BB730)
static int SimLeg(int startLeg, int targetYaw, float speed, uint8_t phys, int hz, double seconds, bool ours, int* zeroOut = nullptr) {
    static void* moves[0x100];
    for (auto& m : moves) m = &g_move;
    memset(&g_move, 0, sizeof g_move);
    At<uint32_t>(&g_move, 0x4C) = 0x20000u; // force leg rotation active even at slow speed
    memset(&g_pawn, 0, sizeof g_pawn);
    At<unsigned>(&g_pawn, 4) = ++g_serial;
    At<void*>(&g_pawn, 0x28) = &g_world;
    At<uint64_t>(&g_pawn, 0x2C) = 0x200000000ULL + g_serial;
    At<uint8_t>(&g_pawn, 0x68) = phys;
    At<uint8_t>(&g_pawn, 0x4FE) = 1;
    At<void*>(&g_pawn, 0x5FC) = moves;
    At<int>(&g_pawn, 0xF8) = targetYaw;          // pawn facing target so clamp never clips
    At<int>(&g_pawn, 0x550) = -32768;            // GoBackLegAngleLimitMin
    At<int>(&g_pawn, 0x554) = 32767;             // GoBackLegAngleLimitMax
    At<int>(&g_pawn, 0x558) = 1000;              // LegAngleLimitFudge
    At<uint32_t>(&g_pawn, 0x41C) = 8u;           // going forward flag
    At<int>(&g_pawn, 0x548) = startLeg;
    double rad = targetYaw * (turning::kTwoPi / 65536.0);
    At<float>(&g_pawn, 0x100) = (float)(speed * std::cos(rad));
    At<float>(&g_pawn, 0x104) = (float)(speed * std::sin(rad));

    Ours(ours);
    const float dt = 1.0f / (float)hz;
    const int ticks = (int)std::lround(seconds * hz);
    int zeros = 0;
    for (int i = 0; i < ticks; ++i) {
        int before = At<int>(&g_pawn, 0x548);
        ((void(__fastcall*)(void*, void*, float))0x12BB730)(&g_pawn, nullptr, dt);
        int after = At<int>(&g_pawn, 0x548);
        if (std::abs(Wrap16(targetYaw - before)) > 2 && after == before) ++zeros;
    }
    if (zeroOut) *zeroOut = zeros;
    return Wrap16(At<int>(&g_pawn, 0x548));
}

static void TestLegRotation() {
    printf("\n=== 2a. LegRotation (0x12BB730) ===\n");
    const int rates[] = { 30, 62, 144, 500, 1000, 2000 };
    struct Case { const char* name; int start, target; float speed; uint8_t phys; double secs; };
    const Case cases[] = {
        { "run full +90 (0.5s)",    0, 16384, 600.0f, 1, 0.5 },
        { "slow +45 (0.5s)",        0,  8192,  20.0f, 1, 0.5 },
        { "falling +90 (0.5s)",     0, 16384, 600.0f, 2, 0.5 },
        { "wrap 30000->-30000", 30000, -30000, 600.0f, 1, 0.5 },
    };
    for (const auto& c : cases) {
        int ref = SimLeg(c.start, c.target, c.speed, c.phys, 62, c.secs, false);
        int refTurn = Wrap16(ref - c.start);
        printf("  %s (ref 62Hz: %d, turn=%d)\n", c.name, ref, refTurn);
        for (int hz : rates) {
            int st = SimLeg(c.start, c.target, c.speed, c.phys, hz, c.secs, false);
            int cu = SimLeg(c.start, c.target, c.speed, c.phys, hz, c.secs, true);
            int stTurn = Wrap16(st - c.start), cuTurn = Wrap16(cu - c.start);
            double stErr = (double)(stTurn - refTurn) / std::abs(refTurn) * 100.0;
            double cuErr = (double)(cuTurn - refTurn) / std::abs(refTurn) * 100.0;
            printf("    %4d Hz  stock=%6d (%+6.2f%%)  ours=%6d (%+6.2f%%)\n", hz, st, stErr, cu, cuErr);
            CheckNear(c.name, hz, cuTurn, refTurn, std::abs(refTurn) * 0.01);
        }
    }
    // Small angle & end position exact (shows stock dead zone at 500/1000/2000 Hz!)
    // Query 0x12B0850 for the exact integer target yaw of the velocity vector (0x12B0850 truncates acos*32768/pi).
    float smallVel[3] = { (float)std::cos(200 * turning::kTwoPi / 65536.0), (float)std::sin(200 * turning::kTwoPi / 65536.0), 0.0f };
    int smallWant = ((int(__cdecl*)(float*))0x12B0850)(smallVel);
    printf("  Dead zone & exact end position (0 -> %d slow 10s, 0 -> 16384 run 3s):\n", smallWant);
    for (int hz : rates) {
        int stSmall = SimLeg(0, 200, 20.0f, 1, hz, 10.0, false);
        int cuSmall = SimLeg(0, 200, 20.0f, 1, hz, 10.0, true);
        int stBig   = SimLeg(0, 16384, 600.0f, 1, hz, 3.0, false);
        int cuBig   = SimLeg(0, 16384, 600.0f, 1, hz, 3.0, true);
        printf("    %4d Hz  small(%d): stock=%4d ours=%4d | run(16384): stock=%5d ours=%5d\n",
               hz, smallWant, stSmall, cuSmall, stBig, cuBig);
        CheckNear("leg small exact end", hz, cuSmall, smallWant, 0.0);
        CheckNear("leg run exact end", hz, cuBig, 16384, 0.0);
        if (hz >= 500) CheckTrue("stock slow small stalls at 0", hz, stSmall == 0);
    }
    // External write reset check
    Ours(true);
    SimLeg(0, 1000, 20.0f, 1, 500, 0.01, true);
    At<int>(&g_pawn, 0x548) = 12345; // simulate script overwrite
    ((void(__fastcall*)(void*, void*, float))0x12BB730)(&g_pawn, nullptr, 1.0f / 500.0f);
    CheckTrue("leg external overwrite respected", 500, std::abs(Wrap16(At<int>(&g_pawn, 0x548) - 12345)) < 100);
}

// ---- 2b. TdSkelControlLazySpring (0x1223210)
static void InitLazy(int startLazy, float interpTime, bool ignoreSlomo = false) {
    memset(&g_pawn, 0, sizeof g_pawn);
    memset(&g_ctrl, 0, sizeof g_ctrl);
    memset(&g_mesh, 0, sizeof g_mesh);
    memset(&g_lazy, 0, sizeof g_lazy);
    memset(&g_worldInfo, 0, sizeof g_worldInfo);
    g_activePawn = &g_pawn;
    At<void*>(&g_mesh, 0x4C) = &g_pawn;
    At<void*>(&g_pawn, 0x1CC) = &g_ctrl;
    At<unsigned>(&g_lazy, 4) = ++g_serial;
    At<void*>(&g_lazy, 0x28) = &g_mesh;
    At<uint64_t>(&g_lazy, 0x2C) = 0x300000000ULL + g_serial;
    At<float>(&g_lazy, 0x48) = 1.0f;             // ControlStrength > 1e-5
    At<uint8_t>(&g_lazy, 0xC4) = 0;              // AffectedAxis = Yaw
    At<uint8_t>(&g_lazy, 0xC5) = 0;              // SourceAxis = Yaw (+0xF8)
    At<int>(&g_lazy, 0xC8) = 1000;               // MaxAngle
    At<int>(&g_lazy, 0xCC) = -1000;              // MinAngle
    At<float>(&g_lazy, 0xD0) = interpTime;       // InterpolateTime
    At<float>(&g_lazy, 0xD4) = 0.25f;            // SpringMultiplier
    At<uint32_t>(&g_lazy, 0xD8) = ignoreSlomo ? 2u : 0u;
    At<int>(&g_lazy, 0xE8) = startLazy;          // LazyRotation
}

static int SimLazyStep(int start, int target, float interpTime, int hz, double seconds, bool ours, bool ignoreSlomo = false) {
    Ours(ours);
    InitLazy(start, interpTime, ignoreSlomo);
    At<int>(&g_ctrl, 0xF8) = target;
    const float dt = 1.0f / (float)hz;
    const int ticks = (int)std::lround(seconds * hz);
    for (int i = 0; i < ticks; ++i) {
        if (ignoreSlomo) At<float>(&g_worldInfo, 0xC48) = dt;
        ((void(__fastcall*)(void*, void*, float, void*))0x1223210)(&g_lazy, nullptr, ignoreSlomo ? dt * 0.2f : dt, &g_mesh);
    }
    return Wrap16(At<int>(&g_lazy, 0xE8));
}

static int SimLazyRamp(float degPerSec, float interpTime, int hz, double seconds, bool ours) {
    Ours(ours);
    InitLazy(0, interpTime, false);
    const float dt = 1.0f / (float)hz;
    const double uPerSec = degPerSec * 65536.0 / 360.0;
    const int ticks = (int)std::lround(seconds * hz);
    int lastLag = 0;
    for (int i = 1; i <= ticks; ++i) {
        int tgt = Wrap16((int)std::llround(uPerSec * i * dt));
        At<int>(&g_ctrl, 0xF8) = tgt;
        ((void(__fastcall*)(void*, void*, float, void*))0x1223210)(&g_lazy, nullptr, dt, &g_mesh);
        lastLag = Wrap16(tgt - At<int>(&g_lazy, 0xE8));
    }
    return lastLag;
}

static void TestLazySpring() {
    printf("\n=== 2b. TdSkelControlLazySpring (0x1223210) ===\n");
    const int rates[] = { 30, 62, 144, 500, 1000, 2000 };
    for (float interpT : { 0.1f, 0.03f, 0.25f }) {
        // Step response over 0.5 s (or 0.1 s for fast 0.03? Wait: use exact 0.5 s for 0.25, and compare at 16/62? No, 0.5s for 0.25, 0.0968s? Wait: 0.5s for 0.25 gives 88%, for 0.1 use target=10000 at 0.5s? At 0.1, e^-5 = 0.0067, still 67 units left -> check 10000 -> 9933! Even better: test T=0.5s with 0.25 AND 0.1s with 30/62/144/500/1000/2000? Use T=0.5s? Wait: for 0.03 at 0.5s it's at target; test T=0.05s at exact rates? 0.5s/10 isn't integer ticks at 62Hz! Test 0->10000 at T=0.5s for 0.25 and 0.1, AND test ramp lag at 45 deg/s!)
        double secs = interpT >= 0.1f ? 0.5 : 0.5;
        int start = 0, target = (interpT == 0.03f) ? 500 : 10000;
        int ref = SimLazyStep(start, target, interpT, 62, secs, false);
        printf("  step 0->%d interpT=%.2f T=%.1fs (ref 62Hz: %d)\n", target, interpT, secs, ref);
        for (int hz : rates) {
            int st = SimLazyStep(start, target, interpT, hz, secs, false);
            int cu = SimLazyStep(start, target, interpT, hz, secs, true);
            printf("    %4d Hz  stock=%6d  ours=%6d\n", hz, st, cu);
            CheckNear("lazy step", hz, cu, ref, hz == 62 ? 0.0 : std::fmax(2.0, std::abs(ref) * 0.01));
        }
    }
    // Small tail (0 -> 60 with interpT=1.0 over 0.5 s: 60/62 < 1, pure min-step regime!):
    // stock's 1 unit/tick floor finishes in 30 ms at 2000 Hz instead of 968 ms!
    {
        int ref = SimLazyStep(0, 60, 1.0f, 62, 0.5, false);
        printf("  min-step tail 0->60 interpT=1.00 T=0.5s (ref 62Hz: %d)\n", ref);
        for (int hz : rates) {
            int st = SimLazyStep(0, 60, 1.0f, hz, 0.5, false);
            int cu = SimLazyStep(0, 60, 1.0f, hz, 0.5, true);
            printf("    %4d Hz  stock=%4d  ours=%4d\n", hz, st, cu);
            CheckNear("lazy min-step tail", hz, cu, ref, hz == 62 ? 0.0 : 1.0);
            if (hz >= 500) CheckTrue("stock min-step overspeeds", hz, st == 60);
        }
    }
    // Wrap-around 32000 -> -32000 (+1536) and exact end position
    for (int hz : rates) {
        int cu = SimLazyStep(32000, -32000, 0.1f, hz, 1.0, true);
        CheckNear("lazy wrap exact end", hz, cu, -32000, 0.0);
    }
    // bIgnoreSlomo reads WorldInfo+0xC48 instead of scaled dt
    {
        int normal = SimLazyStep(0, 10000, 0.25f, 500, 0.5, true, false);
        int slomo  = SimLazyStep(0, 10000, 0.25f, 500, 0.5, true, true);
        CheckNear("lazy bIgnoreSlomo", 500, slomo, normal, 0.0);
    }
    // Report's 45 deg/s constant turn lag (shows stock 3.77 deg -> 4.53+ deg vs ours consistent)
    {
        int ref = SimLazyRamp(45.0f, 0.1f, 62, 0.5, false);
        int st500 = SimLazyRamp(45.0f, 0.1f, 500, 0.5, false);
        int cu500 = SimLazyRamp(45.0f, 0.1f, 500, 0.5, true);
        int cu2000 = SimLazyRamp(45.0f, 0.1f, 2000, 0.5, true);
        printf("  45 deg/s turn lag (interpT=0.10): stock62=%.2f deg  stock500=%.2f deg  ours500=%.2f deg  ours2000=%.2f deg\n",
               ref * 360.0 / 65536.0, st500 * 360.0 / 65536.0, cu500 * 360.0 / 65536.0, cu2000 * 360.0 / 65536.0);
        CheckTrue("lazy ramp ours closer than stock", 500, std::abs(cu500 - ref) < std::abs(st500 - ref));
    }
}

// ---- 2c. TdSkelControlRandom (0x1223560)
static int SimRandom(int start, int target, float rateMul, int hz, double seconds, bool ours) {
    Ours(ours);
    memset(&g_randCtrl, 0, sizeof g_randCtrl);
    At<unsigned>(&g_randCtrl, 4) = ++g_serial;
    At<void*>(&g_randCtrl, 0x28) = &g_mesh;
    At<uint64_t>(&g_randCtrl, 0x2C) = 0x400000000ULL + g_serial;
    At<uint8_t>(&g_randCtrl, 0xC4) = 0;           // Yaw -> +0xB4
    At<float>(&g_randCtrl, 0xD4) = rateMul;       // TargetInterpolationTime
    At<float>(&g_randCtrl, 0xE4) = 100.0f;        // TimeToUpdate > 0 (keep target fixed)
    At<int>(&g_randCtrl, 0xE8) = start;           // CurrentAngle
    At<int>(&g_randCtrl, 0xEC) = target;          // TargetAngle
    const float dt = 1.0f / (float)hz;
    const int ticks = (int)std::lround(seconds * hz);
    for (int i = 0; i < ticks; ++i) {
        ((void(__fastcall*)(void*, void*, float, void*))0x1223560)(&g_randCtrl, nullptr, dt, &g_mesh);
    }
    CheckNear("random bone rot synced", hz, At<int>(&g_randCtrl, 0xB4), At<int>(&g_randCtrl, 0xE8), 0.0);
    return Wrap16(At<int>(&g_randCtrl, 0xE8));
}

static void TestRandomSway() {
    printf("\n=== 2c. TdSkelControlRandom (0x1223560) ===\n");
    const int rates[] = { 30, 62, 144, 500, 1000, 2000 };
    // Curve match at 0.5 s with slow rate (rateMul = 0.05 -> a62 = 1.5/62 = 0.0242)
    {
        int ref = SimRandom(0, 10000, 0.05f, 62, 0.5, false);
        printf("  curve 0->10000 rateMul=0.05 T=0.5s (ref 62Hz: %d)\n", ref);
        for (int hz : rates) {
            int st = SimRandom(0, 10000, 0.05f, hz, 0.5, false);
            int cu = SimRandom(0, 10000, 0.05f, hz, 0.5, true);
            printf("    %4d Hz  stock=%5d (%+6.2f%%)  ours=%5d (%+6.2f%%)\n",
                   hz, st, (st - ref) * 100.0 / ref, cu, (cu - ref) * 100.0 / ref);
            CheckNear("random curve", hz, cu, ref, ref * 0.01);
        }
    }
    // Dead zone & exact end position (rateMul = 0.5: dead zone 4 at 62Hz, 33 at 500Hz, 133 at 2000Hz)
    printf("  Dead zone & exact end (0 -> 30, rateMul=0.5, T=1.0s; wrap 32500 -> -32500):\n");
    for (int hz : rates) {
        int st = SimRandom(0, 30, 0.5f, hz, 1.0, false);
        int cu = SimRandom(0, 30, 0.5f, hz, 1.0, true);
        int wrap = SimRandom(32500, -32500, 0.5f, hz, 1.0, true);
        printf("    %4d Hz  small(30): stock=%3d  ours=%3d | wrap end=%d\n", hz, st, cu, wrap);
        CheckNear("random small exact end", hz, cu, 30, 0.0);
        CheckNear("random wrap exact end", hz, wrap, -32500, 0.0);
        if (hz >= 500) CheckTrue("stock random small stalls at 0", hz, st == 0);
    }
}

// ---- 3. CrowdAgent height smoothing (0xFBEFD0 / 0xFBFF7E)
static int StepSchedule62(double& acc, float dt) {
    if (!(dt > 0.0f)) return 0;
    acc += (double)dt;
    int steps = 0;
    while (acc + 1e-6 >= H && steps < 4) {
        acc -= H;
        if (acc < 0.0) acc = 0.0;
        ++steps;
    }
    if (acc >= H) acc = std::fmod(acc, H);
    return steps;
}

struct CrowdRun { float x, z; int traces, aware, zeroZFrames, activeFrames; };
// mode: 0 = pure stock (no 62Hz throttle, no 0xFBFF7E), 1 = old ai.cpp (62Hz zeroed interpZ), 2 = ours (62Hz counters + 0xFBFF7E)
static CrowdRun SimCrowd(int hz, double seconds, int mode) {
    Ours(mode == 2);
    memset(&g_spawner, 0, sizeof g_spawner);
    memset(&g_crowd, 0, sizeof g_crowd);
    g_conformTraces = 0;
    g_awareQueries = 0;

    At<uint32_t>(&g_spawner, 0xEC) = 4u;          // bConformToWorld
    At<float>(&g_spawner, 0xF0) = 200.0f;         // ConformTraceDist
    At<int>(&g_spawner, 0xF4) = 10;               // ConformTraceInterval
    At<int>(&g_spawner, 0x16C) = 15;              // AwareUpdateInterval
    At<float>(&g_spawner, 0x224) = 100.0f;        // ReActionDelay
    At<float>(&g_spawner, 0x238) = 40000.0f;      // MaxYawRate

    At<void*>(&g_crowd, 0x1C0) = &g_spawner;
    At<float>(&g_crowd, 0x1CC) = 1000.0f;         // NextActionTime
    At<float>(&g_crowd, 0x100) = 100.0f;          // Velocity.X = 100 UU/s
    At<int>(&g_crowd, 0x218) = 9;                 // trigger first conform trace on tick 1 so Z climbs from the start

    const float dt = 1.0f / (float)hz;
    const int ticks = (int)std::lround(seconds * hz);
    double acc = 0.0;
    int zeroZ = 0, active = 0;
    auto tickAgent = (void(__fastcall*)(void*, void*, void*, float))0xFBEFD0;

    for (int i = 0; i < ticks; ++i) {
        float prevZ = At<float>(&g_crowd, 0xF0);
        bool hadSlope = std::fabs(At<float>(&g_crowd, 0x1F0)) > 1e-4f;
        if (mode == 0) {
            tickAgent(&g_spawner, nullptr, &g_crowd, dt);
        } else {
            float cdt = dt > 0.033f ? 0.033f : dt;
            int steps = StepSchedule62(acc, cdt);
            int& awareCnt = At<int>(&g_crowd, 0x21C);
            int& conformCnt = At<int>(&g_crowd, 0x218);
            float& interpZ = At<float>(&g_crowd, 0x1F0);
            if (steps == 0) {
                --awareCnt;
                --conformCnt;
                if (mode == 2) {
                    tickAgent(&g_spawner, nullptr, &g_crowd, dt);
                } else {
                    float saved = interpZ; interpZ = 0.0f;
                    tickAgent(&g_spawner, nullptr, &g_crowd, dt);
                    interpZ = saved;
                }
            } else if (steps > 1) {
                int preA = awareCnt, preC = conformCnt;
                awareCnt += steps - 1;
                conformCnt += steps - 1;
                bool willConform = conformCnt + 1 >= 10;
                float saved = interpZ;
                if (mode == 1 && !willConform) interpZ = saved * (float)steps;
                tickAgent(&g_spawner, nullptr, &g_crowd, dt);
                if (mode == 1 && !willConform) interpZ = saved;
                if (preA + steps > 15 && awareCnt == 0) awareCnt = (preA + steps) % 15;
                if (preC + steps > 10 && conformCnt == 0) conformCnt = (preC + steps) % 10;
            } else {
                tickAgent(&g_spawner, nullptr, &g_crowd, dt);
            }
        }
        float nowZ = At<float>(&g_crowd, 0xF0);
        if (hadSlope) {
            ++active;
            if (nowZ == prevZ) ++zeroZ;
        }
    }
    return { At<float>(&g_crowd, 0xE8), At<float>(&g_crowd, 0xF0), g_conformTraces, g_awareQueries, zeroZ, active };
}

static void TestCrowdHeight() {
    printf("\n=== 3. CrowdAgent height smoothing (0xFBEFD0 / 0xFBFF7E, slope=0.5, Vx=100, T=2.0s) ===\n");
    const int rates[] = { 30, 62, 144, 500, 1000, 2000 };
    CrowdRun ref = SimCrowd(62, 2.0, 0);
    printf("  ref 62Hz: X=%.2f Z=%.4f traces=%d aware=%d\n", ref.x, ref.z, ref.traces, ref.aware);
    for (int hz : rates) {
        CrowdRun oldMod = SimCrowd(hz, 2.0, 1);
        CrowdRun cu     = SimCrowd(hz, 2.0, 2);
        double err = (cu.z / ref.z - 1.0) * 100.0;
        printf("    %4d Hz  old_ai: Z=%8.4f zeroZ=%4d/%-4d | ours: Z=%8.4f (%+5.2f%%) zeroZ=%4d/%-4d traces=%d aware=%d\n",
               hz, oldMod.z, oldMod.zeroZFrames, oldMod.activeFrames,
               cu.z, err, cu.zeroZFrames, cu.activeFrames, cu.traces, cu.aware);
        if (hz == 62) {
            CheckNear("crowd Z bit-for-bit 62Hz", hz, cu.z, ref.z, 0.0);
        } else {
            // At 30 Hz stock clamps dt to 0.033f (X travels 99% of 200 UU -> compare Z/X ratio too)
            double wantZ = ref.z * (cu.x / ref.x);
            CheckNear("crowd Z matches 62Hz", hz, cu.z, wantZ, wantZ * 0.015);
        }
        CheckTrue("crowd moves Z every frame", hz, cu.zeroZFrames == 0);
        CheckNear("crowd conform traces stay 62Hz", hz, cu.traces, ref.traces, 1.0);
        CheckNear("crowd aware updates stay 62Hz", hz, cu.aware, ref.aware, 1.0);
        if (hz >= 500) CheckTrue("old ai.cpp had >80% zero-Z frames", hz, oldMod.zeroZFrames * 100 > oldMod.activeFrames * 80);
    }
}

static void Setup() {
    game::Load();
    // Initialize UE3 GMath.SinTab (0x2028088, 16384 floats)
    float* sine = (float*)0x2028088;
    for (int i = 0; i < 16384; ++i) sine[i] = (float)std::sin(i * turning::kTwoPi / 16384.0);
    // Imports used by real functions
    At<void*>((void*)0x1A8B684, 0) = (void*)_CIacos;
    At<void*>((void*)0x1A8B7C8, 0) = (void*)rand;
    // Scratch memory & GWorld
    static Blob<0x10000> scratch;
    *(char**)0x20186E0 = scratch.b;
    *(char**)0x20186E4 = scratch.b + sizeof scratch.b;
    g_hashTable[0x24 / 4] = (void*)StubHashOverlap;
    g_floorTable[0x2D8 / 4] = (void*)StubFloorNotVol;
    At<void*>(&g_floorActor, 0) = g_floorTable;
    *(void**)0x1FFBCA4 = &g_world;
    At<void*>(&g_world, 0x11C) = &g_hashPtr;

    // Hook external engine callbacks
    game::Jump(0x00EEF970, (void*)StubSetRotation);
    game::Jump(0x011C3390, (void*)StubCastTdPawn);
    game::Jump(0x0084D560, (void*)StubCastPawn);
    game::Jump(0x011F3660, (void*)StubCastBotPawn);
    game::Jump(0x012BA920, (void*)StubGetMove);
    game::Jump(0x00B822C0, (void*)StubGetWorldInfo);
    game::Jump(0x012B0900, (void*)StubHeavyWeapon);
    game::Jump(0x00D132A0, (void*)StubSkelBaseTick);
    game::Jump(0x00FBD450, (void*)StubFindPath);
    game::Jump(0x00FBC610, (void*)StubPathDir);
    game::Jump(0x00B83190, (void*)StubWorldTime);
    game::Jump(0x00C10F70, (void*)StubMultiLineCheck);
    game::Jump(0x00C12050, (void*)StubMoveActor);
    game::Jump(0x01238D47, (void*)BotLoopExit);

    // Setting off must install nothing
    g_cfgSmoothTurning = false;
    CHECK(turning::Early());
    CHECK(g_patches.empty());

    // Setting on installs all hooks & patches
    g_cfgSmoothTurning = true;
    CHECK(turning::Early());
    CHECK(g_patches.size() == 8);
    Ours(false);
}
} // namespace

int main() {
    Setup();
    TestEnemyTurning();
    TestLegRotation();
    TestLazySpring();
    TestRandomSway();
    TestCrowdHeight();
    printf("\nturning_test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails != 0;
}
