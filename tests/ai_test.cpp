// Offline test for src/rate/ai.cpp: every fixed AI/weapon/HUD/ghost/crowd formula must match
// stock 62 Hz behaviour across 31, 62, 124, 496, 992, and 3968 Hz.
#include "../src/rate/ai.cpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace ub { // offline stubs for core/script symbols
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool HookScript(const char*, ScriptHandler) { return true; }
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool IsA(const void*, const void*) { return false; }
void Log(const char*, ...) {}
bool CfgBool(const char*, const char*, bool def) { return def; }
void ScriptCall::original() {}
ModuleReg::ModuleReg(Module*) {}
}

static int fails;
static void Check(const char* what, double hz, double got, double want, double tol) {
    bool ok = std::fabs(got - want) <= tol;
    if (!ok) ++fails;
    printf("%-4s %-42s %6.0f Hz  got %10.4f  want %10.4f\n", ok ? "ok" : "FAIL", what, hz, got, want);
}

static int StockGhostRotate(int smoothYaw, int targetYaw, float dt) {
    int diff = Wrap16(targetYaw - smoothYaw);
    float a = dt / 0.07f;
    if (a > 1.0f) a = 1.0f;
    return Wrap16(smoothYaw + (int)((float)diff * a));
}

int main() {
    const double rates[] = { 31, 62, 124, 496, 992, 3968 };

    // F01: PlayerDistance double accumulator (600 s @ 600 UU/s = 360,000 UU)
    for (double hz : rates) {
        double sum = 0.0; float wrote = 0.0f, field = 0.0f;
        float dt = (float)(1.0 / hz);
        int n = (int)std::lround(600.0 * hz);
        for (int i = 0; i < n; ++i) {
            float delta = 600.0f * dt;
            field = StepDoubleAccum(sum, wrote, field, delta);
        }
        Check("F01 PlayerDistance (600 s @ 600 UU/s)", hz, field, 360000.0, 5.0);
    }

    // F02 / F04 / F07: 62 Hz schedule cadence over 2.0 s (124 stock slots)
    for (double hz : rates) {
        double acc = 0.0; float dt = (float)(1.0 / hz);
        int n = (int)std::lround(2.0 * hz);
        int totalSteps = 0, activeTicks = 0;
        for (int i = 0; i < n; ++i) {
            int s = StepSchedule62(acc, dt);
            totalSteps += s;
            if (s > 0) ++activeTicks;
        }
        Check("F02/F04/F07 StepSchedule62 total slots", hz, totalSteps, 124.0, 0.0);
        if (hz >= 62.0) {
            Check("F02/F04/F07 StepSchedule62 active ticks", hz, activeTicks, 124.0, 0.0);
        }
    }

    // F03: TdAIManager visibility round-robin for 6 bots over 60 stock ticks (0.968 s)
    for (double hz : rates) {
        const int bots = 6;
        double acc = 0.0; float dt = (float)(1.0 / hz);
        int n = (int)std::lround((60.0 / 62.0) * hz);
        int visIdx = 0, visWindow = 0;
        int updates[bots] = {};
        for (int i = 0; i < n; ++i) {
            int steps = StepSchedule62(acc, dt);
            if (steps == 0) {
                visWindow = 0;
            } else {
                visIdx = (visIdx + steps) % bots;
                visWindow = steps;
            }
            for (int b = 0; b < bots; ++b) {
                if (IsIndexInVisWindow(b, visIdx, bots, visWindow)) ++updates[b];
            }
        }
        int minU = updates[0], maxU = updates[0];
        for (int b = 1; b < bots; ++b) {
            if (updates[b] < minU) minU = updates[b];
            if (updates[b] > maxU) maxU = updates[b];
        }
        Check("F03 AIManager vis updates/bot min", hz, minU, 10.0, 0.0);
        Check("F03 AIManager vis updates/bot max", hz, maxU, 10.0, 0.0);
    }

    // F05 / F08 / F09 / F13: strict Count > Rate timer & Sleep with kStockTimer01 = 0.01605 s
    for (double hz : rates) {
        if (hz < 62.0) continue; // at 31 Hz, 1 tick is 32.26 ms (natural floor)
        float dt = (float)(1.0 / hz);
        int n = (int)std::lround(1.0 * hz);
        float count = 0.0f;
        int fires = 0;
        for (int i = 0; i < n; ++i) {
            count += dt;
            if (count > kStockTimer01) { // matches AActor::UpdateTimers strict Count > Rate
                ++fires;
                count = 0.0f;            // non-looping re-arm discards remainder
            }
        }
        Check("F05/F08/F09 non-looping 0.01605 s fires/s", hz, fires, 62.0, 0.0);
    }

    // F06: UpdatePathInFrames countdown (N = 5 external, N = 2 native PreSuperTick)
    for (double hz : rates) {
        if (hz < 62.0) continue;
        float dt = (float)(1.0 / hz);
        // External write N = 5
        double delay = 0.0; int frames = 5;
        double firedAt = -1.0;
        for (int i = 1; i <= (int)std::lround(0.2 * hz); ++i) {
            if (StepFrameDelayPre(delay, frames, dt)) {
                firedAt = i * (1.0 / hz);
                break;
            }
        }
        Check("F06 UpdatePathInFrames=5 external (ms)", hz, firedAt * 1000.0, (5.0 / 62.0) * 1000.0, 0.5);

        // Native write N = 2 inside PreSuperTick (Tick decrements 2 -> 1 on tick 1)
        delay = 0.0; frames = 0; firedAt = -1.0;
        for (int i = 1; i <= (int)std::lround(0.2 * hz); ++i) {
            if (StepFrameDelayPre(delay, frames, dt)) {
                firedAt = i * (1.0 / hz);
                break;
            }
            if (i == 1) frames = 1; // PreSuperTick set 2, stock Tick decremented to 1
            StepFrameDelayPost(delay, frames, dt);
        }
        Check("F06 UpdatePathInFrames=2 in-tick (ms)", hz, firedAt * 1000.0, (2.0 / 62.0) * 1000.0, 0.5);
    }

    // F12: TdBotPawn.CheckFire 1-stock-tick delay after AskToBurst
    for (double hz : rates) {
        if (hz < 62.0) continue;
        float dt = (float)(1.0 / hz);
        double delay = 0.0;
        bool bNewBurst = true;
        double firstFire = -1.0;
        for (int i = 0; i < (int)std::lround(0.1 * hz); ++i) {
            if (StepBurstDelayPre(delay, false, bNewBurst, dt)) {
                if (bNewBurst) {
                    bNewBurst = false;
                    delay = (double)kStockTimer01;
                } else {
                    firstFire = i * (1.0 / hz);
                    break;
                }
            }
        }
        Check("F12 CheckFire burst start delay (ms)", hz, firstFire * 1000.0, (1.0 / 62.0) * 1000.0, 0.5);
    }

    // F15: TdTimeTrialHUD.DrawStarRating fade 255 -> 60 (FadeTime = 0.75)
    double stockStarTime = 0.0;
    {
        float fade = 255.0f;
        for (int i = 1; i <= 200; ++i) {
            float a = ((float)ub::kStockDt / 0.75f) * (255.0f - 60.0f);
            int next = (int)(fade - a);
            fade = (float)(next < 60 ? 60 : next);
            if (fade <= 60.0f) { stockStarTime = i * ub::kStockDt; break; }
        }
    }
    for (double hz : rates) {
        double acc = 0.0; float fade = 255.0f, dt = (float)(1.0 / hz);
        double doneAt = -1.0;
        for (int i = 1; i <= (int)std::lround(2.0 * hz); ++i) {
            float effDt = StarFadeEffectiveDt(acc, dt, 0.75f, 255.0f, 60.0f);
            float a = (effDt / 0.75f) * (255.0f - 60.0f);
            int next = (int)(fade - a);
            fade = (float)(next < 60 ? 60 : next);
            if (fade <= 60.0f) { doneAt = i * (1.0 / hz); break; }
        }
        Check("F15 DrawStarRating fade time (s)", hz, doneAt, stockStarTime, std::max(0.005, 1.0 / hz));
    }

    // F16: TdGhostPawnBase.RotateSmooth (large 90 deg turn, small 25-unit turn, wraparound)
    int stockYaw90 = 0;
    for (int i = 0; i < 10; ++i) stockYaw90 = StockGhostRotate(stockYaw90, 16384, (float)ub::kStockDt);
    for (double hz : rates) {
        float dt = (float)(1.0 / hz);
        // 90 deg turn over 10 stock ticks
        int smooth = 0, target = 0; double yawF = 0.0; bool init = false;
        int n = (int)std::lround((10.0 / 62.0) * hz);
        for (int i = 0; i < n; ++i) {
            int rotYaw = (i == 0) ? 16384 : smooth;
            smooth = GhostRotateSmoothStep(rotYaw, smooth, target, yawF, init, dt);
        }
        Check("F16 Ghost RotateSmooth 90 deg @ 10 ticks", hz, smooth, stockYaw90, 5.0);

        // Small 25-unit turn must NOT stall at high FPS
        smooth = 0; target = 0; yawF = 0.0; init = false;
        int nSmall = (int)std::lround(1.0 * hz);
        for (int i = 0; i < nSmall; ++i) {
            int rotYaw = (i == 0) ? 25 : smooth;
            smooth = GhostRotateSmoothStep(rotYaw, smooth, target, yawF, init, dt);
        }
        Check("F16 Ghost RotateSmooth small turn (25)", hz, smooth, 25.0, 1.0);

        // Wraparound 32700 -> -32700 (+136 units)
        smooth = 32700; target = 32700; yawF = 0.0; init = false;
        for (int i = 0; i < nSmall; ++i) {
            int rotYaw = (i == 0) ? -32700 : smooth;
            smooth = GhostRotateSmoothStep(rotYaw, smooth, target, yawF, init, dt);
        }
        Check("F16 Ghost RotateSmooth wrap (-32700)", hz, smooth, -32700.0, 1.0);
    }

    // F17: ACrowdAgent ConformTraceInterval=10, AwareUpdateInterval=15 over 1.0 s (62 stock ticks)
    for (double hz : rates) {
        double acc = 0.0; float dt = (float)(1.0 / hz);
        int n = (int)std::lround(1.0 * hz);
        int awareCnt = 0, conformCnt = 0, awareFires = 0, conformFires = 0;
        float z = 0.0f, interpZ = 10.0f; // 10 UU per 62 Hz tick -> 100 UU over 10 ticks
        for (int i = 0; i < n; ++i) {
            float cdt = dt > 0.033f ? 0.033f : dt;
            int steps = StepSchedule62(acc, cdt);
            if (steps == 0) {
                --awareCnt; --conformCnt;
                // simulate stock increment + zeroed interpZ
                ++awareCnt; ++conformCnt;
            } else {
                int preA = awareCnt, preC = conformCnt;
                if (steps > 1) { awareCnt += steps - 1; conformCnt += steps - 1; }
                ++awareCnt;
                if (awareCnt >= 15) {
                    awareCnt = 0; ++awareFires;
                    if (steps > 1 && preA + steps > 15) awareCnt = (preA + steps) % 15;
                }
                ++conformCnt;
                if (conformCnt >= 10) {
                    conformCnt = 0; ++conformFires; z += interpZ;
                    if (steps > 1 && preC + steps > 10) conformCnt = (preC + steps) % 10;
                } else {
                    z += interpZ * (float)steps;
                }
            }
        }
        Check("F17 CrowdAgent AwareUpdate fires/s", hz, awareFires, 4.0, 0.0);
        Check("F17 CrowdAgent ConformTrace fires/s", hz, conformFires, 6.0, 0.0);
    }

    // Door/Head-stand: FailedLandingCount reaches 150 at 150/62 = 2.419 s at every rate
    for (double hz : rates) {
        double acc = 0.0; float dt = (float)(1.0 / hz);
        int count = 0; double launchAt = -1.0;
        for (int i = 1; i <= (int)std::lround(3.0 * hz); ++i) {
            int steps = StepSchedule62(acc, dt);
            int pre = count;
            count = FailedLandingPrepare(pre, steps);
            ++count; // stock failed-landing increment
            FailedLandingFinish(pre, count, steps);
            if (count >= 150) { launchAt = i * (1.0 / hz); break; }
        }
        int counts = 0; count = 0; acc = 0;                   // the pushes come at these counts exactly, none may be jumped over
        for (int i = 0; i < (int)std::lround(6 * hz) && count <= 300; ++i) {
            int steps = StepSchedule62(acc, dt), pre = count;
            count = FailedLandingPrepare(pre, steps); ++count;
            if (steps && count >= 150 && count % 50 == 0) ++counts;
            FailedLandingFinish(pre, count, steps);
        }
        Check("Head-stand pushes at 150, 200, 250, 300", hz, counts, 4, 0);
        Check("Head-stand FailedLanding 150 launch (s)", hz, launchAt, 150.0 / 62.0, std::max(0.02, 1.0 / hz));
    }

    // Spread schedules: same number of steps per second, exactly one per tick at 62 Hz, and objects loaded together step in different frames.
    for (bool spread : { false, true }) {
        g_spread = spread;
        for (int hz : { 62, 144, 650, 1000 }) {
            Schedule62 crowd[8]; int total = 0, most = 0, uneven = 0;
            for (int f = 0; f < hz * 10; ++f) {
                int now = 0;
                for (auto& c : crowd) { int k = c.step(1.0f / hz); now += k; if (hz == 62 && k != 1) ++uneven; }
                total += now; if (now > most) most = now;
            }
            Check(spread ? "spread: steps of 8 in 10 s" : "together: steps of 8 in 10 s", hz, total, 4960, 8);
            if (hz == 62) Check("one step per tick", hz, uneven, 0, 0);
            if (hz >= 650) Check(spread ? "spread: most steps in one frame" : "together: most steps in one frame", hz, most, spread ? 1 : 8, spread ? 1 : 0);   // 8 points in 10 frames: two may meet
        }
    }
    printf("%d failures\n", fails);
    return fails != 0;
}
