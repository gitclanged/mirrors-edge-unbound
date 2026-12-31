// One engine tick per rendered frame with the real frame time, at any rate.
//
//  * The stock timer waits in Sleep(0) steps for a 62 FPS cap. Ours has no cap unless the player asks for one, and a requested cap
//    is held with a high-resolution timer. The wait stays where it was: before input is read, so a cap adds no input delay.
//  * The game's wait for the render thread is moved from the end of a frame to its start, before input is read (late_input.h). After any
//    wait the window messages are fetched again, because the engine collects key presses at the end of the frame before.
//  * UWorld::Tick refuses steps below 0.0005 s, so the game would run too fast above 2000 FPS. That floor is removed.
//  * The world clocks are 32-bit floats that get one small addition per tick. After 17 minutes at 500 FPS every addition is rounded
//    down by 2.3 % and time trials run slow. The sums are kept in double precision here, the game still reads its floats.
#include "../core/core.h"
#include "late_input.h"
#include "pace.h"
#include <cstdlib>
#include <intrin.h>
#include <cstring>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x2
#endif

namespace {
constexpr uintptr_t kNow = 0x2027FA8, kLast = 0x1F98618, kStarted = 0x1F98620, kDelta = 0x1F723E0, kSecPerCycle = 0x2020738, kFixedStep = 0x2020790;

float g_limit;                 // frames per second, 0 = none
HANDLE g_timer;
double g_next;                 // when the next frame may start
void(__cdecl* oUpdateTime)();
bool g_late; LateInput g_lateInput; double g_idle;             // how long the game stood still at the end of the last frame

double EngineNow() {
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    return (double)q.QuadPart * ub::Global<double>(kSecPerCycle) + 16777216.0;      // the engine's own clock
}

void WaitUntil(double t) {
    for (;;) {
        double left = t - EngineNow();
        if (left <= 0) return;
        if (left > 0.0012 && g_timer) {                                              // sleep most of it, spin the last part
            LARGE_INTEGER due; due.QuadPart = -(LONGLONG)((left - 0.0007) * 1e7);
            if (SetWaitableTimer(g_timer, &due, 0, nullptr, nullptr, FALSE)) { WaitForSingleObject(g_timer, 100); continue; }
        }
        for (int i = 0; i < 32; ++i) _mm_pause();
    }
}

void SayHowLate(double now, double waited) {                  // now and then one line, so that the log shows whether it works
    static double next, sum, rest; static int n; if (!next) next = now + 10;
    sum += waited; rest += g_idle; ++n;
    if (now > next) { ub::Log("input: read %.2f ms later than the frame could have started, on average, and %.2f ms of waiting left at the end of it", sum / n * 1000, rest / n * 1000);
        next = now + 60; sum = rest = 0; n = 0; }
}
void __fastcall FrameFence(void* fence, void* edx, int left, int messages) {
    ub::slow::Scope in(ub::Shared().watch.game, "frame fence");
    double t = EngineNow(); ((void(__fastcall*)(void*, void*, int, int))0xB30CA0)(fence, edx, left, messages); g_idle = EngineNow() - t;
}

void __cdecl UpdateTime() {
    if (!(ub::Global<int>(kStarted) & 1) || ub::Global<int>(kFixedStep)) return oUpdateTime();   // first call, or the engine's benchmark mode
    if (ub::Shared().fixedStep > 0) {
        double t = ub::Global<double>(kLast) + ub::Shared().fixedStep;
        ub::Global<double>(kNow) = ub::Global<double>(kLast) = t; ub::Global<double>(kDelta) = ub::Shared().fixedStep;
        return;
    }
    const double came = EngineNow();
    auto& step = ub::Shared().watch.game;
    if (g_limit > 0) {
        ub::slow::Scope in(step, "frame limit");
        double period = 1.0 / g_limit, now = came;
        g_next += period;
        if (g_next < now - period || g_next > now + 2 * period) g_next = now;       // late or restarted: begin a new schedule
        WaitUntil(g_next);
    }
    double begun = EngineNow();
    if (g_late) {
        ub::slow::Scope in(step, "late input");
        WaitUntil(begun + g_lateInput.Next(g_idle, ub::Global<double>(kDelta)));
    }
    const double read = EngineNow();
    {
        ub::slow::Scope in(step, "Anti-Lag input");
        ub::BeforeInput();                                                          // may wait for the display queue to empty
    }
    {
        ub::slow::Scope in(step, "message pump");
        ((void(__cdecl*)())0x10ED590)();                                             // key presses that arrived during the waits
    }
    double now = EngineNow();
    ub::slow::Scope in(step, "picture pace");
    SayHowLate(now, now - begun); ub::PicturePace(begun - came, read - begun, now - read, g_idle);
    ub::Global<double>(kNow) = now;
    ub::Global<double>(kDelta) = now - ub::Global<double>(kLast);
    ub::Global<double>(kLast) = now;
}

// ---- world clocks
float g_minStep = 1e-6f;
struct Clock { void* info; double sum; float wrote; };
Clock g_clock[3];              // 0 TimeSeconds, 1 RealTimeSeconds, 2 AudioTimeSeconds
float g_clockOut;
void __cdecl StepClock(char* info, int which, float dt) {
    Clock& c = g_clock[which];
    float cur = ub::At<float>(info, 0xC34 + 4 * which);
    if (c.info != info || cur != c.wrote) { c.info = info; c.sum = cur; }             // new level, or something set the clock
    c.sum += dt;
    g_clockOut = c.wrote = (float)c.sum;
}
// Replaces "addss xmm0, clock" inside UWorld::Tick. In: xmm0 = step, ebp = WorldInfo. Out: xmm0 = new clock. Keeps everything else.
__declspec(naked) void ClockCommon() {
    __asm {
        pushad
        sub esp, 112
        movups [esp], xmm1
        movups [esp + 16], xmm2
        movups [esp + 32], xmm3
        movups [esp + 48], xmm4
        movups [esp + 64], xmm5
        movups [esp + 80], xmm6
        movups [esp + 96], xmm7
        mov eax, [esp + 144]        // which clock, pushed by the entry
        push ecx
        movss [esp], xmm0
        push eax
        push ebp
        call StepClock
        add esp, 12
        movups xmm1, [esp]
        movups xmm2, [esp + 16]
        movups xmm3, [esp + 32]
        movups xmm4, [esp + 48]
        movups xmm5, [esp + 64]
        movups xmm6, [esp + 80]
        movups xmm7, [esp + 96]
        add esp, 112
        popad
        movss xmm0, g_clockOut
        lea esp, [esp + 4]
        ret
    }
}
__declspec(naked) void ClockGame()  { __asm { push 0 } __asm { jmp ClockCommon } }
__declspec(naked) void ClockReal()  { __asm { push 1 } __asm { jmp ClockCommon } }
__declspec(naked) void ClockAudio() { __asm { push 2 } __asm { jmp ClockCommon } }

bool CallAt(uintptr_t at, const char* pre, size_t preLen, void* fn, const char* expect, size_t len, const char* what) {
    uint8_t b[16]; memset(b, 0x90, sizeof b);
    memcpy(b, pre, preLen);
    b[preLen] = 0xE8; *(int32_t*)(b + preLen + 1) = (int32_t)((uintptr_t)fn - (at + preLen + 5));
    return ub::PatchBytes(at, b, expect, len, what);
}

bool Early() {
    g_limit = ub::CfgFloat("Rate", "Limit", 0);
    if (g_limit < 10) g_limit = 0;                         // 0 = none
    g_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    bool ok = ub::HookFn(0x404140, (void*)UpdateTime, (void**)&oUpdateTime, "\x55\x8B\xEC\x83\xEC\x18\xF6\x05\x20\x86\xF9\x01\x01", 13, "frame timer");
    g_late = ub::CfgBool("Rate", "LateInput", false); ub::PatchCall(0x404DA7, 0xB30CA0, (void*)FrameFence, "wait for the render thread");
    void* m = &g_minStep;
    ok &= ub::PatchBytes(0xB5BA20, &m, "\xCC\x8B\xB9\x01", 4, "smallest time step");
    ok &= CallAt(0xB5BA58, "", 0, (void*)ClockGame, "\xF3\x0F\x58\x85\x34\x0C\x00\x00", 8, "game clock");
    ok &= CallAt(0xB5B9B9, "", 0, (void*)ClockReal, "\xF3\x0F\x58\x85\x38\x0C\x00\x00", 8, "real clock");
    ok &= CallAt(0xB5B9D4, "\xF3\x0F\x10\x44\x24\x60", 6, (void*)ClockAudio, "\xF3\x0F\x10\x85\x3C\x0C\x00\x00\xF3\x0F\x58\x44\x24\x60", 14, "audio clock");
    return ok;
}
void Ready() {
    ub::RegisterMenuSetting("Rate", "Limit", [](const char* v) { float f = (float)atof(v); g_limit = f < 10 ? 0 : f; });
    ub::RegisterMenuSetting("Rate", "LateInput", [](const char* v) { g_late = *v != '0'; g_lateInput = {}; });      // starts again from no wait
    if (g_limit > 0) ub::Log("frame rate limit: %.0f", g_limit); else ub::Log("frame rate limit: none");
}
} // namespace
UB_MODULE(rate, "Rate", Early, Ready, nullptr, nullptr);
