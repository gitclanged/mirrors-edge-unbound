// Time-dependent physics around the solver. Use the clock of the code doing
// the work: component dt for cloth and sleep, submitted scene time for contact,
// and particle-manager time (which can be zero) for mesh debris.
#include "../core/core.h"
#include <algorithm>
#include <cmath>
#include <cfloat>

namespace {
constexpr float reference = (float)ub::kStockDt;
inline double Steps(float dt) { return dt / (double)reference; }

// P1/P4. Adaptive setTiming already divides elapsed by the selected iteration
// count. Allow any positive quotient through. Keep the original fallback for
// zero/paused steps. The fixed paths jump past these instructions. simulate
// gets the unchanged elapsed argument (ESP+24 before PUSH EBP, +28 after).
// xorps xmm1,xmm1 / comiss xmm0,xmm1 / ja +8 / movss xmm0,[old minimum]
bool AdaptiveSteps() {
    static const char small[] = "\x0F\x57\xC9\x0F\x2F\xC1\x77\x08\xF3\x0F\x10\x05\x64\x0B\xBF\x01";
    static const char floorStep[] = "\xF3\x0F\x10\x0D\x64\x0B\xBF\x01\x0F\x2F\xC1\x73\x03\x0F\x28\xC1";
    bool ok = ub::PatchBytes(0xAC17C9, small, floorStep, 16, "adaptive primary step");
    ok &= ub::PatchBytes(0xAC1906, small, floorStep, 16, "adaptive rigid step");
    ok &= ub::PatchBytes(0xAC19AF, small, floorStep, 16, "adaptive fluid step");
    ok &= ub::PatchBytes(0xAC1A68, small, floorStep, 16, "adaptive cloth step");
    return ok;
}

// Only the world call, downstream of the effects hook's skip and catch-up.
// AC1700 is cdecl, caller pops 16. Do not advance on a skipped submission.
double sceneSeconds;
float readbackSquared = .0001f;
float SquaredTolerance(float dt) {
    double r = Steps(dt);
    return (float)(.0001f*r*r);
}
void __cdecl Submit(void* scene, float dt, float step, int fixed) {
    if (dt > 0) {
        sceneSeconds += dt;
        readbackSquared = SquaredTolerance(dt);
    }
    ((void(__cdecl*)(void*, float, float, int))0xAC1700)(scene, dt, step, fixed);
}

// P5. Only these two callers submit kinematic targets. F8C580 is a cdecl
// matrix comparison (caller pops 12). Keep determinant tests and teleports.
// Targets are prepared on world ticks even when effects skip a submission.
float PoseTolerance(float tolerance, float dt) {
    return dt > 0 ? (float)(tolerance*Steps(dt)) : tolerance;
}
int __cdecl SameTarget(void* a, void* b, float tolerance) {
    void* world = ub::Global<void*>(0x1FFBCA4);
    void* level = world ? ub::At<void*>(world, 0x50) : nullptr;
    auto actors = level ? ub::At<void**>(level, 0x3C) : nullptr;
    if (actors && actors[0]) tolerance = PoseTolerance(tolerance, ub::At<float>(actors[0], 0xC40));
    return ((int(__cdecl*)(void*, void*, float))0xF8C580)(a, b, tolerance);
}
void* oReadback;
uintptr_t checkRotation = 0xEA3D6F;
__declspec(naked) void Readback() {
    __asm {
        comiss xmm1, readbackSquared
        jmp dword ptr [checkRotation]
    }
}

// P6. D24C6B passes the owner-scaled component dt to D4AFA0 (ret 4).
// Scale only the normal projection term, before velocity clamps and both
// submission paths. In particular never add the scene's owed time here:
// these increments are issued on every active component update.
constexpr float windPerSecond = .01f * 62;
inline float WindScale(float dt) { return dt * windPerSecond; }
void* oWind;
uintptr_t projectWind = 0xD4B1A6;
__declspec(naked) void Wind() {
    __asm {
        movss xmm4, [esp+68h]
        mulss xmm4, windPerSecond
        jmp dword ptr [projectWind]
    }
}

// P8/P9. Direct indexing by UObject::ObjectInternalInteger. On a collision
// discard the old tag's time, never apply it to a different object.
struct Clock { void* owner; double value; };
template<size_t N> double& TimeFor(Clock (&slots)[N], void* object) {
    Clock& s = slots[ub::At<unsigned>(object, 4) % N];
    if (s.owner != object) s = {object, 0};
    return s.value;
}
Clock asleep[16384], sliding[4096];
int SleepTicks(int ticks, double& fraction, float dt) {
    double total = ticks + fraction + Steps(dt);
    int next = (int)std::clamp(total + 1e-7, 0., 6.);
    fraction = next < 6 ? total-next : 0;
    return next;
}
void __fastcall SleepTime(void* mesh, void*, float dt) {
    int& n = ub::At<int>(mesh, 0x310);
    n = SleepTicks(n, TimeFor(asleep, mesh), dt);
}
void __fastcall Awake(void* mesh) {
    auto& s = asleep[ub::At<unsigned>(mesh, 4) % _countof(asleep)];
    if (s.owner == mesh) s.value = 0;
}
void *oSleep, *oAwake;
uintptr_t afterCounter = 0xD24D64;
__declspec(naked) void Sleeping() {
    __asm {
        // D24B60 aligns ESP and keeps its scaled argument at EBP+8.
        mov ecx, ebx
        push [ebp+8]
        call SleepTime
        jmp dword ptr [afterCounter]
    }
}
__declspec(naked) void Waking() {
    __asm {
        mov ecx, ebx
        call Awake
        jmp dword ptr [oAwake]
    }
}

bool HoldSlide(double now, double& last, bool reported) {
    if (reported) last = now;
    return now-last < reference;
}
void __fastcall AfterBody(void* actor, void* edx, float dt) {
    // Original Actor::vf230, thiscall, ret 4. KActor immediately consumes
    // and clears bit 2. Extend that observation only while sliding (bit 3).
    ((void(__fastcall*)(void*, void*, float))0xEA3E60)(actor, edx, dt);
    unsigned& flags = ub::At<unsigned>(actor, 0x1F8);
    if ((flags & 8) && HoldSlide(sceneSeconds, TimeFor(sliding, actor), (flags & 4) != 0))
        flags |= 4;
}

// P10/P12. F8EDD0 publishes either the variable dt or zero followed by
// step*iterations. E84930 forwards that delta to every emitter, but gates
// culling and fade feedback on +68. Carry time over ineligible calls only.
struct Feedback { void* system; double elapsed; };
thread_local Feedback pending[256];
thread_local float feedbackDt = reference;
using ParticlesFn = void(__fastcall*)(void*, void*, float);
ParticlesFn oParticles;
void __fastcall Particles(void* system, void* edx, float dt) {
    auto& item = pending[((uintptr_t)system >> 4) % 256];
    if (item.system != system) item = {system, 0};
    if (dt > 0) item.elapsed += dt;
    float saved = feedbackDt;
    feedbackDt = (float)item.elapsed;
    if (ub::At<int>(system, 0x68)) item.elapsed = 0;
    // One timing per particle system, outside its loop over emitters.
    const double start = ub::Now();
    oParticles(system, edx, dt);
    ub::Shared().particleUs.fetch_add(unsigned((ub::Now() - start) * 1e6), std::memory_order_relaxed);
    feedbackDt = saved;
}
float CullLimit(float squared, bool grow, float dt) {
    if (dt <= 0) return squared;
    double factor = std::pow(grow ? 1.01f : .99f, Steps(dt));
    return (float)std::min((double)FLT_MAX, squared*factor);
}
float __fastcall Cull(void* system, int grow) {
    return CullLimit(ub::At<float>(system, 0x50), grow != 0, feedbackDt);
}
void *oGrow, *oShrink;
uintptr_t storeLimit = 0xE834CD, floorLimit = 0xE835D2;
__declspec(naked) void Grow() {
    __asm {
        mov ecx, esi
        mov edx, 1
        call Cull
        sub esp, 4
        fstp dword ptr [esp]
        movss xmm0, [esp]
        add esp, 4
        jmp dword ptr [storeLimit]
    }
}
__declspec(naked) void Shrink() {
    __asm {
        mov ecx, esi
        xor edx, edx
        call Cull
        sub esp, 4
        fstp dword ptr [esp]
        movss xmm0, [esp]
        add esp, 4
        jmp dword ptr [floorLimit]
    }
}
float Budget(float x, float add, float remove, float dt) {
    if (dt <= 0) return x;
    if (dt == reference)
        return add > 0 ? x + std::min(add, .1f*x+1) : x - std::min(remove, .1f*x);
    if (add > 0)
        return x + std::min(add, (float)((x+10.)*std::expm1(std::log1p(.1)*Steps(dt))));
    return x - std::min(remove, (float)(-x*std::expm1(std::log1p(-.1)*Steps(dt))));
}
float __fastcall Removal(void* emitter) {
    return Budget(ub::At<float>(emitter, 0x28), ub::At<float>(emitter, 0x20),
                  ub::At<float>(emitter, 0x24), feedbackDt);
}
void* oBudget;
uintptr_t applyBudget = 0x10AD31C;
__declspec(naked) void Fade() {
    __asm {
        // EDI is emitter. Resume before stock rounding and removal queue.
        mov ecx, edi
        call Removal
        sub esp, 4
        fstp dword ptr [esp]
        movss xmm1, [esp]
        add esp, 4
        jmp dword ptr [applyBudget]
    }
}

// P11. For the three box modes only, the cross product length before the
// angular cap is sin(error). Integrate complete reference corrections while
// batching, then the fractional residual. Free spin stays in radians/sec.
double Alignment(double sine, double correction, double r) {
    if (!(correction > 0) || !(r > 0)) return 0;
    double initial = std::asin(std::clamp(sine, 0., 1.));
    double angle = initial, cap = correction;
    while (r >= 1 && angle > 0) {
        angle -= std::min(cap, std::sin(angle));
        r -= 1;
    }
    if (r > 0 && angle > 0) {
        // A saturated correction removes a constant angle per stock
        // step. Only the unsaturated cross product is proportional.
        double step = std::sin(angle);
        if (cap < step*(1-1e-6)) angle -= r*cap; // allow for float cross-product rounding
        else angle *= std::pow(std::max(0., 1-step/angle), r);
    }
    return initial-angle;
}
float Spin(float* axis, const float* omega, float sine, float dt) {
    if (!(dt > 0)) return 0;
    double r = Steps(dt), ref2 = 0, align2 = 0;
    for (int i = 0; i < 3; ++i) {
        double delta = axis[i] + omega[i]*ub::kStockDt;
        ref2 += delta*delta;
        align2 += (double)axis[i]*axis[i];
    }
    if (ref2 <= 1e-6) return 0;
    double len = std::sqrt(align2);
    double scale = len > 0 ? Alignment(sine, len, r)/len : 0;
    double mag2 = 0;
    for (int i = 0; i < 3; ++i) {
        axis[i] = (float)(omega[i]*dt + axis[i]*scale);
        mag2 += (double)axis[i]*axis[i];
    }
    if (!(mag2 > 0)) return 0;
    double mag = std::sqrt(mag2);
    for (int i = 0; i < 3; ++i) axis[i] = (float)(axis[i]/mag);
    return (float)std::min(mag, 2.5*r);
}
void* oSpin;
uintptr_t quaternion = 0x10D1655, noTurn = 0x10D17C3;
__declspec(naked) void SpinStep() {
    __asm {
        // 10D0780 aligned frame, ret 12. X87 stack empty at this point.
        // XMM4/1/5 correction, ESI+28 angular velocity. Reuse the game's
        // rotation-vector scratch. ESP+C is unused when correction is zero.
        movss xmm2, [ebp+8]
        comiss xmm2, reference
        je original
        xorps xmm3, xmm3
        comiss xmm2, xmm3
        jbe unchanged
        lea eax, [esp+0DCh]
        movss [eax], xmm4
        movss [eax+4], xmm1
        movss [eax+8], xmm5
        lea ecx, [esi+28h]
        push [ebp+8]
        push [esp+10h]
        push ecx
        push eax
        call Spin
        fstp dword ptr [esp]
        movss xmm1, [esp]
        add esp, 16
        xorps xmm4, xmm4
        comiss xmm1, xmm4
        jbe unchanged
        movss xmm3, [esp+0DCh]
        movss xmm0, [esp+0E0h]
        movss xmm2, [esp+0E4h]
        jmp dword ptr [quaternion]
    unchanged:
        jmp dword ptr [noTurn]
    original:
        jmp dword ptr [oSpin]
    }
}

bool InstallPhysicsRate() {
    bool ok = AdaptiveSteps();
    ok &= ub::PatchCall(0xD46396, 0xF8C580, (void*)SameTarget, "primitive target tolerance");
    ok &= ub::PatchCall(0xDC4383, 0xF8C580, (void*)SameTarget, "skeletal target tolerance");
    if (ub::PatchCall(0xAC2E86, 0xAC1700, (void*)Submit, "world simulation clock")) {
        ok &= ub::HookFn(0xEA3D68, (void*)Readback, &oReadback, "\x0F\x2F\x0D\xC0\xD1\xAC\x01", 7, "body readback distance");
        ok &= ub::PatchCall(0xEA452A, 0xEA3E60, (void*)AfterBody, "slide contact timeout");
    } else ok = false;
    ok &= ub::HookFn(0xD4B19E, (void*)Wind, &oWind, "\xF3\x0F\x10\x25\x64\x2E\xAA\x01", 8, "cloth wind");
    ok &= ub::HookFn(0xD24D5E, (void*)Waking, &oAwake, "\x89\xBB\x10\x03\x00\x00", 6, "clear sleep time")
       && ub::HookFn(0xD24D55, (void*)Sleeping, &oSleep, "\x83\x83\x10\x03\x00\x00\x01", 7, "mesh sleep time");
    if (ub::HookFn(0xE84930, (void*)Particles, (void**)&oParticles, "\x56\x57\x8B\xF1\x33\xFF", 6, "debris feedback time")) {
        ok &= ub::HookFn(0xE834C5, (void*)Grow, &oGrow, "\xF3\x0F\x59\x05\x20\xA2\xC6\x01", 8, "grow culling distance");
        ok &= ub::HookFn(0xE835CA, (void*)Shrink, &oShrink, "\xF3\x0F\x59\x05\x70\xA4\xC6\x01", 8, "shrink culling distance");
        ok &= ub::HookFn(0x10AD2D7, (void*)Fade, &oBudget, "\xF3\x0F\x10\x57\x20", 5, "debris fade budget");
    } else ok = false;
    ok &= ub::HookFn(0x10D15A4, (void*)SpinStep, &oSpin, "\xF3\x0F\x10\x55\x08", 5, "box debris spin");
    return ok;
}
} // namespace
UB_MODULE(physicsRate, "PhysicsRate", InstallPhysicsRate, nullptr, nullptr, nullptr);
