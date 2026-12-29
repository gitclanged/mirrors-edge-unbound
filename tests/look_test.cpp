// Offline tests for src/rate/look.cpp: verifies every formula across 31, 62, 124, 496, 992, and 3968 Hz
// against 62 Hz stock simulations, and verifies OutParmRec / return-value handling of replaced script handlers.
#include "../src/rate/look.cpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ub {
static int g_origCalls = 0;
static void (*g_origHook)(ScriptCall&) = nullptr;
void Log(const char*, ...) {}
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool IsA(const void*, const void*) { return false; }
bool HookScript(const char*, ScriptHandler) { return true; }
void ScriptCall::original() { if (!done) { done = true; ++g_origCalls; if (g_origHook) g_origHook(*this); } }
ModuleReg::ModuleReg(Module*) {}
} // namespace ub

static int g_fails = 0;
static void Check(const char* what, double hz, double got, double want, double tol) {
    bool ok = std::fabs(got - want) <= tol;
    if (!ok) ++g_fails;
    printf("%-4s %-42s %6.0f Hz  got %10.3f  want %10.3f (tol %.3f)\n",
           ok ? "ok" : "FAIL", what, hz, got, want, tol);
}
static void CheckBool(const char* what, double hz, bool got, bool want) {
    bool ok = (got == want);
    if (!ok) ++g_fails;
    printf("%-4s %-42s %6.0f Hz  got %10s  want %10s\n",
           ok ? "ok" : "FAIL", what, hz, got ? "true" : "false", want ? "true" : "false");
}

// Mirror of src/rate/interp.cpp Weyl rounding for verifying M-06 / M-08 / PM2-08 with interp.cpp active.
static int WeylRound(double v, uint32_t& s) {
    s += 0x9E3779B9u;
    return (int)std::floor(v + s * (1.0 / 4294967296.0));
}

int main() {
    const double rates[] = { 31, 62, 124, 496, 992, 3968 };

    // ---- 1. M-01 / PM2-01: UpdateMeleeAutoLockOn compounding RLerp
    {
        const int checkpoints[] = { 4, 6, 10, 15 }; // stock ticks (0.0645, 0.0968, 0.1613, 0.2419 s)
        int stockRem[4] = {};
        {
            int cur = 0, focus = 8192;
            float p = 0.0f;
            for (int t = 1; t <= 15; ++t) {
                p = std::min(1.0f, p + 2.0f * (float)ub::kStockDt);
                cur = (p >= 1.0f) ? focus : cur + (int)((float)Wrap(focus - cur) * p);
                for (int c = 0; c < 4; ++c) if (t == checkpoints[c]) stockRem[c] = Wrap(focus - cur);
            }
        }
        for (double hz : rates) {
            int cur = 0, focus = 8192;
            float p = 0.0f, dt = (float)(1.0 / hz);
            double rem = 0.0;
            int total = (int)std::lround(15.0 * hz / 62.0);
            for (int t = 1; t <= total; ++t) {
                float nextP = p;
                cur = Wrap(cur + StepAutoLockYaw(cur, focus, p, dt, nextP, rem));
                p = nextP;
                for (int c = 0; c < 4; ++c) {
                    int targetTick = (int)std::lround(checkpoints[c] * hz / 62.0);
                    if (t == targetTick) {
                        char b[64];
                        sprintf(b, "M-01 AutoLockOn err @ %d/62 s", checkpoints[c]);
                        Check(b, hz, Wrap(focus - cur), stockRem[c], 82.0); // < 1% of 8192 UU
                    }
                }
            }
        }
    }

    // ---- 2. M-02: UpdateMeleeAutoLockOn soft-lock breakaway
    // 32 stock ticks = 16/31 s = 0.516129 s: exact multiple of every rate in `rates[]`.
    for (double hz : rates) {
        double dt = 1.0 / hz, rem = 0.0, inCarry = 0.0;
        int totalTurn = 0, n = (int)std::lround(32.0 * hz / 62.0);
        double elapsed = n * dt;
        // 20 deg/s = 3641 UU/s at 0.1 scale
        double scale = SoftLockBreakScale(100.0, 2000.0f, 1.0f); // clamps to 0.1
        for (int i = 0; i < n; ++i) {
            double raw = 3641.0 * dt + inCarry;
            int inDelta = (int)std::trunc(raw);
            inCarry = raw - inDelta;
            totalTurn += ScaleWithCarry(inDelta, scale, rem);
        }
        Check("M-02 SoftLockBreak 20 deg/s 32/62s", hz, totalTurn, 3641.0 * elapsed * 0.1, 2.0);
    }

    // ---- 3. M-03: ConstrainAxis outer-40% dampening (TdMove_Grab HangFreeTurn at 15634 UU)
    {
        // Continuous ODE reference from 9830 UU toward 16384 UU at 10 deg/s (1820 UU/s) for 10 s:
        // dtheta/dt = (1820 / (0.4 * 16384)) * (16384 - theta) -> 16384 - 6554 * exp(-1820*10/6553.6) = 15976.3 UU
        double ref10 = 16384.0 - (16384.0 - 9830.0) * std::exp(-1820.0 * 10.0 / (16384.0 * 0.4));
        for (double hz : rates) {
            double dt = 1.0 / hz, inCarry = 0.0;
            int angle = 9830, n = (int)std::lround(10.0 * hz);
            AxisCarry st;
            for (int i = 0; i < n; ++i) {
                double raw = 1820.0 * dt + inCarry;
                int delta = (int)std::trunc(raw);
                inCarry = raw - delta;
                ConstrainAxisStep(angle, -16384, 16384, dt / 0.2, delta, st);
                angle += delta;
            }
            Check("M-03 ConstrainAxis damp +10 deg/s", hz, angle, ref10, 40.0);
            CheckBool("M-03 Grab HangFreeTurn (>=15634)", hz, angle >= 15634, true);
        }
        // Negative direction symmetry
        for (double hz : rates) {
            double dt = 1.0 / hz, inCarry = 0.0;
            int angle = -9830, n = (int)std::lround(10.0 * hz);
            AxisCarry st;
            for (int i = 0; i < n; ++i) {
                double raw = -1820.0 * dt + inCarry;
                int delta = (int)std::trunc(raw);
                inCarry = raw - delta;
                ConstrainAxisStep(angle, -16384, 16384, dt / 0.2, delta, st);
                angle += delta;
            }
            Check("M-03 ConstrainAxis damp -10 deg/s", hz, angle, -ref10, 40.0);
        }
    }

    // ---- 4. M-07: ConstrainAxis out-of-bounds pullback
    {
        int stock12 = 8192;
        for (int i = 0; i < 12; ++i) stock12 += (int)((double)(0 - stock12) * (ub::kStockDt / 0.2));
        for (double hz : rates) {
            double dt = 1.0 / hz;
            int angle = 8192, n12 = (int)std::lround(12.0 * hz / 62.0), nEnd = (int)std::lround(1.5 * hz);
            AxisCarry st;
            for (int i = 1; i <= nEnd; ++i) {
                int delta = 0;
                ConstrainAxisStep(angle, -10000, 0, dt / 0.2, delta, st);
                angle += delta;
                if (i == n12) Check("M-07 ConstrainAxis pull @ 12/62 s", hz, angle, stock12, 20.0);
            }
            Check("M-07 ConstrainAxis pull @ 1.5 s", hz, angle, 3.0, 5.0);
        }
    }

    // ---- 5. PM2-05: Walking CheckForCameraCollision closed-loop ConstrainAxis
    {
        struct Case { int init; double h; };
        const Case cases[] = { { -12000, 0.50 }, { -1000, 0.75 }, { -250, 0.75 } };
        const int stockTicks = 30; // 30/62 s = 15/31 s: exact multiple of every rate in `rates[]`
        for (const auto& cs : cases) {
            double r0 = 1.0 - (1.0 - cs.h) * (ub::kStockDt / 0.2);
            double want = (double)cs.init * std::pow(r0, (double)stockTicks);
            for (double hz : rates) {
                double dt = 1.0 / hz;
                int pitch = cs.init, n = (int)std::lround(stockTicks * hz / 62.0);
                AxisCarry st;
                for (int i = 0; i < n; ++i) {
                    int minPitch = (int)((double)pitch * cs.h);
                    double effH = (pitch < 0) ? (double)minPitch / (double)pitch : cs.h;
                    int delta = 0;
                    ConstrainAxisStep(pitch, minPitch, 32768, dt / 0.2, delta, st, true, effH);
                    pitch += delta;
                }
                char b[64];
                sprintf(b, "PM2-05 WalkCam init=%d h=%.2f", cs.init, cs.h);
                Check(b, hz, pitch, want, std::max(5.0, std::fabs(want) * 0.01));
            }
        }
    }

    // ---- 6. M-04: GrabJump yaw threshold
    {
        for (double hz : rates) {
            float dt = (float)(1.0 / hz);
            double slowYaw = 15000.0 * dt; // 82 deg/s (< 102.5 deg/s) -> must NOT suppress
            double fastYaw = 21000.0 * dt; // 115 deg/s (full stick) -> MUST suppress
            CheckBool("M-04 GrabJump slow (15k UU/s)", hz,
                      GrabJumpShouldSuppressYaw(0.02f, 28000, (int)slowYaw, true, slowYaw, dt), false);
            CheckBool("M-04 GrabJump fast (21k UU/s)", hz,
                      GrabJumpShouldSuppressYaw(0.02f, 28000, (int)fastYaw, true, fastYaw, dt), true);
            CheckBool("M-04 GrabJump neg fast (-21k)", hz,
                      GrabJumpShouldSuppressYaw(0.02f, -28000, (int)(-fastYaw), true, -fastYaw, dt), true);
        }
        // Exact 62 Hz boundary parity with stock `int(yawFloat) > 300`
        float dt62 = (float)ub::kStockDt;
        CheckBool("M-04 62 Hz boundary +300.9", 62, GrabJumpShouldSuppressYaw(0.02f, 28000, 300, true, 300.9, dt62), false);
        CheckBool("M-04 62 Hz boundary +301.0", 62, GrabJumpShouldSuppressYaw(0.02f, 28000, 301, true, 301.0, dt62), true);
        CheckBool("M-04 62 Hz boundary -300.9", 62, GrabJumpShouldSuppressYaw(0.02f, -28000, -300, true, -300.9, dt62), false);
        CheckBool("M-04 62 Hz boundary -301.0", 62, GrabJumpShouldSuppressYaw(0.02f, -28000, -301, true, -301.0, dt62), true);
    }

    // ---- 7. M-06 / PM2-07: LookAt EffectiveLookAtTime + interp.cpp Weyl rounding
    {
        struct Case { float T; int ticks62; int init; };
        const Case cases[] = { { 0.1f, 6, 16384 }, { 0.2f, 12, 8000 }, { 0.8f, 48, 16384 }, { 0.2f, 31, 150 } };
        for (const auto& cs : cases) {
            double a0 = std::min(1.0, ub::kStockDt / cs.T);
            double want = (double)cs.init * std::pow(1.0 - a0, cs.ticks62);
            for (double hz : rates) {
                float dt = (float)(1.0 / hz);
                float tEff = EffectiveLookAtTime(cs.T, dt);
                float frac = std::min(1.0f, dt / tEff);
                int cur = 0, n = (int)std::lround(cs.ticks62 * hz / 62.0);
                uint32_t s = 0;
                for (int i = 0; i < n; ++i) {
                    int delta = Wrap(cs.init - cur);
                    cur = Wrap(cur + WeylRound((double)delta * frac, s));
                }
                char b[64];
                sprintf(b, "M-06 LookAt T=%.1f init=%d", cs.T, cs.init);
                Check(b, hz, Wrap(cs.init - cur), want, std::max(3.0, cs.init * 0.01));
            }
        }
    }

    // ---- 8. M-08 / PM2-08: Verify interp.cpp Weyl Divide_RotatorFloat already solves bResetCameraLook
    for (double hz : rates) {
        double dt = 1.0 / hz;
        // M-08: 300 UU over 1.0 s (sample midpoint at exact elapsed time `nHalf * dt`, finish once `remT <= 0`)
        int cur = 300; uint32_t s = 0;
        int nHalf = (int)std::lround(30.0 * hz / 62.0); // 30/62 s: exact multiple of every rate
        double tMid = nHalf * dt;
        int tick = 0;
        for (double t = 0.0; t < 1.0 - 1e-9; t += dt) {
            double remT = 1.0 - t;
            double denom = std::max(1.0, remT / dt);
            cur += WeylRound((double)(-cur) / denom, s);
            ++tick;
            if (tick == nHalf) Check("M-08 ResetLook 300 UU @ 30/62s (interp)", hz, cur, 300.0 * (1.0 - tMid), 4.0);
        }
        Check("M-08 ResetLook 300 UU @ end (interp)", hz, cur, 0.0, 1.0);
        // PM2-08: 80 UU over 0.2 s
        cur = 80; s = 0;
        int nMid2 = (int)std::lround(6.0 * hz / 62.0); // 6/62 s: exact multiple of every rate
        double tMid2 = nMid2 * dt;
        tick = 0;
        for (double t = 0.0; t < 0.2 - 1e-9; t += dt) {
            double remT = 0.2 - t;
            double denom = std::max(1.0, remT / dt);
            cur += WeylRound((double)(-cur) / denom, s);
            ++tick;
            if (tick == nMid2) Check("PM2-08 MeleeAirAbove 80 UU @ 6/62s", hz, cur, 80.0 * (1.0 - tMid2 / 0.2), 4.0);
        }
        Check("PM2-08 MeleeAirAbove 80 UU @ end", hz, cur, 0.0, 1.0);
    }

    // ---- 9. M-09: TdPawn.FaceRotation
    for (double hz : rates) {
        float dt = (float)(1.0 / hz), left = 0.5f;
        int cur = 0, target = 150; double rem = 0.0;
        int nHalf = (int)std::lround(16.0 * hz / 62.0); // 16/62 s = 8/31 s: exact multiple of every rate
        double tMid = nHalf * (1.0 / hz);
        int tick = 0;
        while (left > 1e-6f) {
            cur = Wrap(cur + StepFaceRotationYaw(cur, target, left, dt, rem));
            left -= dt;
            ++tick;
            if (tick == nHalf) Check("M-09 FaceRotation 150 UU @ 16/62s", hz, cur, 150.0 * (tMid / 0.5), 2.0);
        }
        Check("M-09 FaceRotation 150 UU @ end", hz, cur, 150.0, 1.0);
    }

    // ---- 10. M-10: TdMove_Climb.PostConstrainCamera
    for (double hz : rates) {
        double dt = 1.0 / hz, inCarry = 0.0, rem = 0.0;
        int yawAdded = 0, n = (int)std::lround(1.0 * hz);
        // Looking down at 5 deg/s = 910 UU/s for 1.0 s -> rejected pitch = -910 -> yaw transfer = -455
        for (int i = 0; i < n; ++i) {
            double raw = -910.0 * dt + inCarry;
            int rej = (int)std::trunc(raw);
            inCarry = raw - rej;
            if (rej < 0) yawAdded += CarryHalfPitch(rej, rem);
        }
        Check("M-10 Climb PostConstrain 5 deg/s", hz, yawAdded, -455.0, 2.0);
    }

    // ---- 11. PM2-03: DeltaRot.Yaw != 0 deadzone parity
    for (double hz : rates) {
        float dt = (float)(1.0 / hz);
        // TdPlayerInput quadratic ViewAcceleration: aTurn = raw^2 * dt * 12000
        auto aTurnFor = [&](double raw) { return (float)(raw * raw * dt * 12000.0); };
        CheckBool("PM2-03 stick 0.06 mod=1.0", hz, HasRateLookInput(aTurnFor(0.06), 1.0f, dt), false);
        CheckBool("PM2-03 stick 0.08 mod=1.0", hz, HasRateLookInput(aTurnFor(0.08), 1.0f, dt), true);
        CheckBool("PM2-03 stick 0.10 mod=0.4", hz, HasRateLookInput(aTurnFor(0.10), 0.4f, dt), false);
        CheckBool("PM2-03 stick 0.12 mod=0.4", hz, HasRateLookInput(aTurnFor(0.12), 0.4f, dt), true);
    }

    // ---- 12. PM2-02: Walking idle timer throttle & TimerFunctions deduplication
    for (double hz : rates) {
        float dt = (float)(1.0 / hz);
        double accum = kIdleResetInterval;
        int resets = 0, n = (int)std::lround(60.0 * hz);
        for (int i = 0; i < n; ++i)
            if (ShouldRunWalkingIdleReset(true, false, dt, accum)) ++resets;
        Check("PM2-02 Walking idle resets / 60s", hz, resets, 240.0, 2.0);
        // Immediate reset on first active tick after idle
        accum = 0.0;
        ShouldRunWalkingIdleReset(false, false, dt, accum);
        CheckBool("PM2-02 Immediate reset after idle", hz, ShouldRunWalkingIdleReset(true, false, dt, accum), true);
        // Immediate reset when playingIdle == true
        accum = 0.0;
        CheckBool("PM2-02 Immediate stop playingIdle", hz, ShouldRunWalkingIdleReset(true, true, dt, accum), true);
    }

    // ---- 13. PM2-04: WallRun LastJumpLocationDelta tunneling check
    {
        Vec3 lastJump = { 0, 0, 0 }, vel = { 820, 0, 630 };
        for (double hz : rates) {
            float dt = (float)(1.0 / hz);
            Vec3 loc1 = { vel.x * dt, vel.y * dt, vel.z * dt };
            Vec3 loc2 = { vel.x * 2 * dt, vel.y * 2 * dt, vel.z * 2 * dt };
            bool tun1 = WallRunTunneledPastJumpSphere(loc1, vel, lastJump, dt);
            bool tun2 = WallRunTunneledPastJumpSphere(loc2, vel, lastJump, dt);
            bool inside1 = (std::sqrt(loc1.x * loc1.x + loc1.y * loc1.y + loc1.z * loc1.z) < 30.0) || tun1;
            CheckBool("PM2-04 WallRun tick 1 inside/tunnel", hz, inside1, true);
            CheckBool("PM2-04 WallRun tick 2 no false tunnel", hz, tun2, false);
        }
    }

    // ---- 14. Replaced script handlers: OutParmRec (with poisoned `next`) and return value verification
    {
        struct MockFrame { ub::Frame base; void* prev; OutParmRec* outParms; };
        uint8_t moveObj[256] = {}, pawnObj[256] = {}, ctrlObj[256] = {};
        uint8_t locals[64] = {};

        // Test OnConstrainAxis writing caller's DeltaAngle via OutParmRec without reading poisoned `next`
        g_offMoveActiveTime = 0x10; g_offMoveMinLook = 0x20;
        g_fnConstrain = { 0, 4, 8, 12, { (void*)0x1111, 16, 1 } };
        int callerDelta = 0;
        OutParmRec rec = { (void*)0x1111, (uint8_t*)&callerDelta, (OutParmRec*)(uintptr_t)0xDEADBEEF };
        *(int*)(locals + 0) = 8192;
        *(int*)(locals + 4) = -10000;
        *(int*)(locals + 8) = 0;
        *(float*)(locals + 12) = (float)(ub::kStockDt / 0.2);
        MockFrame mf = {}; mf.base.locals = locals; mf.outParms = &rec;
        g_constrainMove = nullptr; g_walkCamSelf = nullptr;
        ub::ScriptCall sc{ moveObj, mf.base, nullptr, false };
        OnConstrainAxis(sc);
        Check("Handler OnConstrainAxis OutParm write", 62, callerDelta, (int)(-8192.0 * (ub::kStockDt / 0.2)), 1.0);

        // Test OnClimbPostConstrain writing caller's DeltaRot via OutParmRec with poisoned `next`
        g_offMovePawnOwner = 0x08; g_offPawnCtrl = 0x08; g_offActorRot = 0x10;
        g_fnPostConstrain = { 0, { (void*)0x2222, 12, 1 } };
        *(void**)(moveObj + g_offMovePawnOwner) = pawnObj;
        *(void**)(pawnObj + g_offPawnCtrl) = ctrlObj;
        *(Rot3*)(pawnObj + g_offActorRot) = { 0, 0, 0 };
        *(Rot3*)(ctrlObj + g_offActorRot) = { 0, 1000, 0 };
        Rot3 callerDR = { 0, 0, 0 };
        OutParmRec rec2 = { (void*)0x2222, (uint8_t*)&callerDR, (OutParmRec*)(uintptr_t)0xDEADBEEF };
        *(Rot3*)(locals + 0) = { -1, 0, 0 }; // odd pitch -> carry 0 on tick 1, -1 on tick 2
        MockFrame mf2 = {}; mf2.base.locals = locals; mf2.outParms = &rec2;
        g_climbMove = nullptr; g_climbPitchRem = 0.0;
        ub::ScriptCall sc2a{ moveObj, mf2.base, nullptr, false };
        OnClimbPostConstrain(sc2a);
        ub::ScriptCall sc2b{ moveObj, mf2.base, nullptr, false };
        OnClimbPostConstrain(sc2b);
        Check("Handler OnClimbPostConstrain OutParm", 62, callerDR.yaw, 1.0, 0.0);

        // Test OnWalkingGetNewIdleTime writes float return value into c.result when skipped
        g_inWalkUpdateView = true; g_walkSkipIdleReset = true; g_idleTimerNameSet = true;
        float retVal = -1.0f;
        ub::ScriptCall sc3{ moveObj, mf.base, &retVal, false };
        int beforeOrig = ub::g_origCalls;
        OnWalkingGetNewIdleTime(sc3);
        Check("Handler GetNewIdleTriggerTime result", 62, retVal, 30.0, 0.0);
        Check("Handler GetNewIdleTriggerTime skipped", 62, ub::g_origCalls - beforeOrig, 0.0, 0.0);
        // Null result pointer must not crash
        ub::ScriptCall sc3Null{ moveObj, mf.base, nullptr, false };
        OnWalkingGetNewIdleTime(sc3Null);
        g_inWalkUpdateView = false; g_walkSkipIdleReset = false;

        // Test OnSetMoveTimer deduplicates TimerFunctions when original() appends a duplicate FName
        g_offMoveTimerFunctions = 0x40;
        g_fnSetMoveTimer.funcName = 0;
        FName buf[4] = { { 42, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 } };
        *(TArrayName*)(moveObj + g_offMoveTimerFunctions) = { buf, 1, 4 };
        *(FName*)(locals + 0) = { 42, 0 };
        ub::g_origHook = [](ub::ScriptCall& sc) {
            auto& arr = ub::At<TArrayName>(sc.self, g_offMoveTimerFunctions);
            arr.data[arr.num++] = sc.local<FName>(g_fnSetMoveTimer.funcName);
        };
        ub::ScriptCall sc4{ moveObj, mf.base, nullptr, false };
        beforeOrig = ub::g_origCalls;
        OnSetMoveTimer(sc4);
        Check("Handler OnSetMoveTimer calls orig", 62, ub::g_origCalls - beforeOrig, 1.0, 0.0);
        Check("Handler OnSetMoveTimer dedup num", 62, (*(TArrayName*)(moveObj + g_offMoveTimerFunctions)).num, 1.0, 0.0);
        // Verify new distinct timer name IS kept
        *(FName*)(locals + 0) = { 99, 0 };
        ub::ScriptCall sc5{ moveObj, mf.base, nullptr, false };
        OnSetMoveTimer(sc5);
        Check("Handler OnSetMoveTimer keeps unique", 62, (*(TArrayName*)(moveObj + g_offMoveTimerFunctions)).num, 2.0, 0.0);
        // Verify walking skip suppresses duplicate OnIdleTimer completely
        g_inWalkUpdateView = true; g_walkSkipIdleReset = true;
        g_idleTimerName = { 42, 0 }; g_idleTimerNameSet = true;
        *(FName*)(locals + 0) = { 42, 0 };
        beforeOrig = ub::g_origCalls;
        ub::ScriptCall sc6{ moveObj, mf.base, nullptr, false };
        OnSetMoveTimer(sc6);
        Check("Handler OnSetMoveTimer walk skipped", 62, ub::g_origCalls - beforeOrig, 0.0, 0.0);
        ub::g_origHook = nullptr;
        g_inWalkUpdateView = false; g_walkSkipIdleReset = false;
    }

    printf("%d failures\n", g_fails);
    return g_fails != 0;
}
