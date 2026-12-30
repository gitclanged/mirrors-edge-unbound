// Frame-rate independence for enemies, weapons, level scripting, crowds, and Time Trial HUD/ghosts.
//
// Findings addressed (from the AI / weapons / scripting audit, 62 Hz reference):
//   F01 (remaining): TdSPTimeTrialGame.RaceInProgress.Tick PlayerDistance accumulated in double precision
//                    (WorldInfo.TimeSeconds and the 0.0005 s step floor are already fixed in frame.cpp).
//   F02 & F07:       TdAI_Pursuit.PursuitMelee.Tick (inherited by TdAi_Celeste) throttles UpdateMoveGoal() and
//                    TestMelee() (OkToMelee Rand() oscillation + reachability probes) to a 62 Hz schedule.
//   F03:             TdAIManager.Tick runs its per-frame squad budgets and round-robin indices on a 62 Hz schedule,
//                    paired with TdAIManager::IsOkToUpdateVisibility (0x012474B0) so each bot updates LOS once per
//                    N/62 s at any frame rate (31 Hz to 4000+ Hz).
//   F04:             TdAI_Riot.Tick throttles SwitchFormationPositions() and UpdateShieldFormation() to 62 Hz so
//                    shield clients are not popped out of SubAction_MoveToGoal 8x+ faster.
//   F05:             TdAIController.NotifyBump's 0.01 s re-enable timer (AActor::SetTimer 0x00EF36F0) is raised to
//                    one stock tick (0.01605 s, matching strict Count > Rate at 62 Hz).
//   F06:             TdAIController.Tick converts UpdatePathInFrames into a real-time countdown (N / 62 s).
//   F08 & F13 (C6):  AActor::Sleep (0x00EEDB50) raises Sleep(0.01) on TdAIController subclasses to 0.01605 s.
//   F09:             TdMove_BotStop's SetMoveTimer(0.01, false, 'CheckFalling') is raised to 0.01605 s.
//   F12:             TdBotPawn.CheckFire preserves the 1-stock-tick delay after AskToBurst() at high frame rates.
//   F15:             TdTimeTrialHUD.DrawStarRating accumulates fractional alpha across frames so star fades do not
//                    speed up above 260 Hz (DrawTrackProgress is in engine.cpp).
//   F16:             TdGhostPawnBase.RotateSmooth uses exact exponential decay matching 62 Hz and a fractional yaw
//                    accumulator so slow ghost turns do not stall at high frame rates.
//   F17:             ACrowdAgent::TickSpecial (0x00FC0240) steps AwareUpdateFrameCount and ConformTraceFrameCount
//                    on a 62 Hz schedule (InterpZTranslation moves every frame in turning.cpp when SmoothTurning=1).
//   F19:             TdWeapon.SpawnTracerEffect subtracts 1/62 s instead of WorldInfo.DeltaSeconds from tracer lifetime.
//   Door/Head-stand: APawn::processLanded (0x00EFF5A0) for TdBotPawn:
//                    (1) prevents ascending JumpOffPawn bots (Velocity.Z > 0) from instantly re-landing on a
//                        non-baseable pawn at high FPS where dZ per tick is tiny (< 1 UU);
//                    (2) paces FailedLandingCount (+0x3C0) and its per-tick random horizontal push to 62 Hz so
//                        wedged doorway bots do not trigger JumpZ launch at 0.33 s (150 ticks @ 450 FPS) or
//                        instakill at 0.67 s (300 ticks) instead of 2.42 s / 4.84 s at 62 Hz.
#include "../core/script.h"
#include <cmath>
#include <cstdint>
#include <cstring>

namespace {

// Slightly below 1/62 s (0.016129032 s) because AActor::UpdateTimers (0x00B544F0) uses strict Count > Rate.
// Fires on Tick 1 at 62 Hz, Tick 2 at 124 Hz, Tick 8 at 496 Hz, Tick 16 at 992 Hz, Tick 64 at 3968 Hz,
// and stays within 0.49 % of 1/62 s at arbitrary high rates.
constexpr float kStockTimer01 = 0.01605f;
constexpr int   kMaxCatchupSteps = 4;

// ---- small pure helpers (unit-tested in tests/ai_test.cpp)

inline int Wrap16(int a) { return (int)(int16_t)a; }

inline double Wrap16Double(double a) {
    a = std::fmod(a, 65536.0);
    if (a >= 32768.0) a -= 65536.0;
    if (a < -32768.0) a += 65536.0;
    return a;
}

// 62 Hz schedule accumulator. Returns how many stock-tick slots elapsed on this frame (0..kMaxCatchupSteps).
// Small epsilon (1e-6) prevents float32 dt rounding (e.g. float(1/62) < 1.0/62.0 by 5e-10) from missing exact multiples.
inline int StepSchedule62(double& acc, float dt) {
    if (!(dt > 0.0f)) return 0;
    acc += (double)dt;
    int steps = 0;
    while (acc + 1e-6 >= ub::kStockDt && steps < kMaxCatchupSteps) {
        acc -= ub::kStockDt;
        if (acc < 0.0) acc = 0.0;
        ++steps;
    }
    if (acc >= ub::kStockDt) acc = std::fmod(acc, ub::kStockDt);
    return steps;
}

// Every schedule below used to start at zero, so everything loaded together (crowds, riot police, the AI manager) did its work in the same
// frame, 62 times a second. Each one now starts at its own point of the 1/62 s. At 62 FPS nothing changes: still one step per tick.
bool g_spread = false;
inline double NextPhase() {
    static uint32_t n = 0;
    if (!g_spread) return 0.0;
    double x = ++n * 0.6180339887498949;       // the golden ratio keeps any number of starting points far apart
    return (x - std::floor(x)) * ub::kStockDt;
}
struct Schedule62 {
    double acc = -1.0;                         // below zero: not started
    int step(float dt) { if (acc < 0.0) acc = NextPhase(); return StepSchedule62(acc, dt); }
};

// F01: double-precision accumulator around a float field that receives one small delta per tick.
inline float StepDoubleAccum(double& sum, float& lastWrote, float preField, float delta) {
    if (preField == 0.0f || preField != lastWrote) sum = (double)preField;
    sum += (double)delta;
    lastWrote = (float)sum;
    return lastWrote;
}

// F03: check whether bot index `idx` falls in the last `window` round-robin slots ending at `curVisIdx`.
inline bool IsIndexInVisWindow(int idx, int curVisIdx, int count, int window) {
    if (count <= 0 || window <= 0 || idx < 0 || idx >= count) return false;
    if (curVisIdx < 0 || curVisIdx >= count) curVisIdx = count - 1;
    if (window >= count) return true;
    int dist = curVisIdx - idx;
    if (dist < 0) dist += count;
    return dist < window;
}

// F06: convert frame countdown `frames` into a real-time delay (frames / 62 s).
// Pre-tick returns true when `frames` was armed to 1 so stock Tick decrements 1 -> 0 and calls ForceNewPath().
inline bool StepFrameDelayPre(double& delayLeft, int& framesField, float dt) {
    if (framesField > 0) {
        delayLeft = (double)framesField * ub::kStockDt;
        framesField = 0;
    }
    if (delayLeft > 0.0) {
        delayLeft -= (double)dt;
        if (delayLeft <= 1e-6) {
            delayLeft = 0.0;
            framesField = 1;
            return true;
        }
    }
    return false;
}

// Handles native writes to UpdatePathInFrames during PreSuperTick inside TdAIController.Tick:
// stock Tick already decremented N -> N-1, so convert the remaining N-1 to (N / 62 - dt).
inline void StepFrameDelayPost(double& delayLeft, int& framesField, float dt) {
    if (framesField > 0) {
        double rem = (double)(framesField + 1) * ub::kStockDt - (double)dt;
        framesField = 0;
        delayLeft = rem > 1e-6 ? rem : 1e-7;
    }
}

// F12: 1-stock-tick delay after bNewBurst triggers AskToBurst().
// Returns true if CheckFire() should run stock logic on this tick, false to skip until 1 stock tick has elapsed.
inline bool StepBurstDelayPre(double& delayLeft, bool bBurstWait, bool bNewBurst, float dt) {
    if (bBurstWait || bNewBurst) {
        delayLeft = 0.0;
        return true;
    }
    if (delayLeft > 0.0) {
        delayLeft -= (double)dt;
        if (delayLeft > 1e-6) return false;
        delayLeft = 0.0;
    }
    return true;
}

// F15: effective RealTimeRenderDelta for TdTimeTrialHUD.DrawStarRating.
// Stock computes int(N - (dt / fadeTime) * delta) which subtracts ceil(Alpha) per frame.
inline float StarFadeEffectiveDt(double& acc, float realDt, float fadeTime, float alphaDone, float alphaFail) {
    float delta = alphaDone - alphaFail;
    if (!(realDt > 0.0f) || !(fadeTime > 0.0f) || !(delta > 0.0f)) return realDt;
    double stockStep = std::ceil((ub::kStockDt / (double)fadeTime) * (double)delta);
    double rate = stockStep / ub::kStockDt;
    acc += rate * (double)realDt;
    int whole = (int)std::floor(acc + 1e-5);
    if (whole < 0) whole = 0;
    acc -= (double)whole;
    if (acc < 0.0) acc = 0.0;
    if (whole == 0) return 0.0f;
    return (float)(((double)whole - 0.5) * (double)fadeTime / (double)delta);
}

// F16: exact exponential ghost yaw smoothing matching 62 Hz stock alpha = min(1, kStockDt / 0.07),
// with fractional yaw state so high frame rates never stall on small angle deltas.
inline int GhostRotateSmoothStep(int rotYaw, int curSmoothYaw, int& targetYaw, double& smoothYawF, bool& init, float dt) {
    if (rotYaw != curSmoothYaw) targetYaw = rotYaw;
    if (!init || std::abs(Wrap16((int)std::llround(smoothYawF) - curSmoothYaw)) > 2) {
        smoothYawF = (double)Wrap16(curSmoothYaw);
        init = true;
    }
    if (!(dt > 0.0f)) return Wrap16(curSmoothYaw);
    double a62 = ub::kStockDt / 0.07;
    double alpha = a62 >= 1.0 ? 1.0 : -std::expm1(std::log1p(-a62) * ((double)dt / ub::kStockDt));
    double diff = Wrap16Double((double)Wrap16(targetYaw) - smoothYawF);
    smoothYawF = Wrap16Double(smoothYawF + diff * alpha);
    return Wrap16((int)std::llround(smoothYawF));
}

// Door/Head-stand (APawn::processLanded): pace FailedLandingCount (+0x3C0) to 62 Hz.
// Returns the count to temporarily place in FailedLandingCount before calling stock processLanded.
inline int FailedLandingPrepare(int preCount, int steps) {
    if (steps == 0 && preCount > 0) return 1; // prevent sub-tick from crossing 150 (JumpZ) or 300 (kill)
    return preCount;
}
// Reconciles FailedLandingCount after stock processLanded returns.
// Returns true if stock took the failed-landing branch on a sub-tick (caller should restore Velocity).
inline bool FailedLandingFinish(int preCount, int& countField, int steps) {
    if (countField == 0) return false; // landed cleanly
    if (steps == 0) {
        countField = preCount;
        return true;
    }
    if (steps > 1) {                                          // the game throws the pawn up at 150, 200, 250 and 300 exactly: stop before, never jump over
        countField = preCount + steps;
        const int push = countField/50*50;
        if (push >= 150 && push > preCount + 1) countField = push - 1;
    }
    return false;
}

// ---- fixed-size zero-allocation per-object state table
template <class T, int N>
struct ObjTable {
    struct Slot { void* key; uint32_t stamp; T val; };
    Slot slots[N]{};
    uint32_t clock = 0;

    T* find(void* key) {
        if (!key) return nullptr;
        for (int i = 0; i < N; ++i) {
            if (slots[i].key == key) { slots[i].stamp = ++clock; return &slots[i].val; }
        }
        return nullptr;
    }
    T& get(void* key) {
        int empty = -1, oldest = 0;
        uint32_t oldStamp = slots[0].stamp;
        for (int i = 0; i < N; ++i) {
            if (slots[i].key == key) { slots[i].stamp = ++clock; return slots[i].val; }
            if (!slots[i].key && empty < 0) empty = i;
            if (slots[i].stamp < oldStamp) { oldStamp = slots[i].stamp; oldest = i; }
        }
        int idx = empty >= 0 ? empty : oldest;
        slots[idx] = { key, ++clock, T{} };
        return slots[idx].val;
    }
};

// ---- UE3 bool property reflection helper (matches src/rate/look.cpp)
struct BoolField { int off = -1; uint32_t mask = 0; };
inline BoolField FindBool(const char* path) {
    void* p = ub::FindObject("BoolProperty", path);
    if (!p) return {};
    return { ub::At<int>(p, 0x64), ub::At<uint32_t>(p, 0x84) };
}
inline bool ValidBool(const BoolField& b) { return b.off >= 0 && b.mask != 0; }
inline bool GetBool(const void* obj, const BoolField& b) { return (ub::At<uint32_t>(obj, b.off) & b.mask) != 0; }

// ---- resolved classes and field offsets (set once in Ready)
void* g_clsTdAIController = nullptr;
void* g_clsTdMoveBotStop = nullptr;

// F01
int g_offTTPlayerDistance = -1;
struct RaceDistState { void* obj = nullptr; double sum = 0.0; float wrote = 0.0f; } g_raceDist;

// F02 & F07
int g_offPursuitMeleeTickDt = -1;
ObjTable<Schedule62, 32> g_pursuitMeleeAcc;
bool g_skipPursuitMelee = false;

// F03
struct AIManagerState { Schedule62 clock; int visWindow = 1; };
int g_offAIMgrTickDt = -1;
int g_offAIMgrControllers = -1;
int g_offAIMgrVisIdx = -1;
ObjTable<AIManagerState, 4> g_aiMgrState;
using IsOkVis_t = int(__fastcall*)(void*, void*, void*);
IsOkVis_t oIsOkVis = nullptr;

// F04
int g_offRiotTickDt = -1;
ObjTable<Schedule62, 16> g_riotAcc;
bool g_skipRiotFormation = false;

// F05
bool g_inNotifyBump = false;
using SetTimer_t = void(__fastcall*)(void*, void*, float, uint32_t, int, int, void*);
SetTimer_t oSetTimer = nullptr;

// F06
int g_offAITickDt = -1;
int g_offUpdatePathInFrames = -1;
ObjTable<double, 64> g_updatePathDelay;

// F08 & F13 Cat 6
using SleepInner_t = void(__fastcall*)(void*, void*, float);
SleepInner_t oSleepInner = nullptr;

// F09
int g_offMoveTimerTime = -1;

// F12
BoolField g_bBotBurstWait, g_bBotNewBurst;
int g_offBotThisTick = -1;
ObjTable<double, 64> g_burstDelay;

// F15
int g_offHUDRenderDelta = -1;
int g_offHUDStarFadeTime = -1, g_offHUDStarDoneAlpha = -1, g_offHUDStarFailAlpha = -1;
struct HUDFadeState { void* hud = nullptr; double starAcc = 0.0; } g_hudFade;

// F16
int g_offActorRot = -1;
int g_offGhostSmoothYaw = -1, g_offGhostTargetYaw = -1;
int g_offGhostRotateDt = -1;
struct GhostYawState { double yawF = 0.0; bool init = false; };
ObjTable<GhostYawState, 8> g_ghostYaw;

// F17
int g_offCrowdSpawner = -1;
int g_offCrowdInterpZ = -1;
int g_offCrowdConformCnt = -1;
int g_offCrowdAwareCnt = -1;
int g_offSpawnerConformInterval = -1;
int g_offSpawnerAwareInterval = -1;
bool g_smoothCrowdZ = false;
ObjTable<Schedule62, 128> g_crowdAcc;
using CrowdTick_t = void(__fastcall*)(void*, void*, float);
CrowdTick_t oCrowdTick = nullptr;

// F19
int g_offActorWorldInfo = -1;
int g_offWIDeltaSeconds = -1;

// Door/Head-stand (APawn::processLanded 0x00EFF5A0, TdBotPawn only)
void* g_clsPawn = nullptr;
void* g_clsTdBotPawn = nullptr;
void* g_clsTdPlayerPawn = nullptr;
int g_offActorVel = -1;
int g_offPawnFailedLanding = -1;
BoolField g_bPawnCanBeBase;
ObjTable<Schedule62, 64> g_botFailLandAcc;
using ProcessLanded_t = void(__fastcall*)(void*, void*, float, float, float, void*, float, int);
ProcessLanded_t oProcessLanded = nullptr;

// ---- script handlers

// F01: keep TdSPTimeTrialGame.RaceInProgress PlayerDistance in double precision
void OnTTRaceTick(ub::ScriptCall& c) {
    if (g_offTTPlayerDistance < 0) { c.original(); return; }
    float& field = c.field<float>(g_offTTPlayerDistance);
    float pre = field;
    if (g_raceDist.obj != c.self) { g_raceDist = { c.self, (double)pre, pre }; }
    field = 0.0f;
    c.original();
    float delta = field;
    field = StepDoubleAccum(g_raceDist.sum, g_raceDist.wrote, pre, delta);
}

// F02 & F07: throttle TdAI_Pursuit.PursuitMelee UpdateMoveGoal() and TestMelee() to 62 Hz
void OnPursuitMeleeTick(ub::ScriptCall& c) {
    if (g_offPursuitMeleeTickDt < 0) { c.original(); return; }
    float dt = c.local<float>(g_offPursuitMeleeTickDt);
    int steps = g_pursuitMeleeAcc.get(c.self).step(dt);
    if (steps == 0) {
        bool prev = g_skipPursuitMelee;
        g_skipPursuitMelee = true;
        c.original();
        g_skipPursuitMelee = prev;
        return;
    }
    c.original();
}
void OnPursuitTestMelee(ub::ScriptCall& c) {
    if (g_skipPursuitMelee) return;
    c.original();
}
void OnAIUpdateMoveGoal(ub::ScriptCall& c) {
    if (g_skipPursuitMelee) return;
    c.original();
}

// F03: TdAIManager.Tick on a 62 Hz schedule + visibility window in IsOkToUpdateVisibility
void OnAIManagerTick(ub::ScriptCall& c) {
    if (g_offAIMgrTickDt < 0) { c.original(); return; }
    float dt = c.local<float>(g_offAIMgrTickDt);
    AIManagerState& st = g_aiMgrState.get(c.self);
    int steps = st.clock.step(dt);
    if (steps == 0) {
        st.visWindow = 0;
        return;
    }
    if (steps > 1 && g_offAIMgrControllers >= 0 && g_offAIMgrVisIdx >= 0) {
        int len = ub::At<int>(c.self, g_offAIMgrControllers + 4);
        if (len > 0) {
            int& idx = ub::At<int>(c.self, g_offAIMgrVisIdx);
            idx = (idx + steps - 1) % len;
        }
    }
    st.visWindow = steps;
    c.original();
}

int __fastcall HookIsOkToUpdateVisibility(void* self, void* edx, void* controller) {
    if (AIManagerState* st = g_aiMgrState.find(self)) {
        if (st->visWindow <= 0) return 0;
        if (st->visWindow > 1 && g_offAIMgrControllers >= 0 && g_offAIMgrVisIdx >= 0) {
            void** arr = ub::At<void**>(self, g_offAIMgrControllers);
            int len = ub::At<int>(self, g_offAIMgrControllers + 4);
            if (!arr || len <= 0) return 0;
            int& visIdx = ub::At<int>(self, g_offAIMgrVisIdx);
            if (visIdx >= len || visIdx < 0) visIdx = len - 1;
            int found = -1;
            for (int i = 0; i < len; ++i) {
                if (arr[i] == controller) { found = i; break; }
            }
            return IsIndexInVisWindow(found, visIdx, len, st->visWindow) ? 1 : 0;
        }
    }
    return oIsOkVis(self, edx, controller);
}

// F04: TdAI_Riot.Tick formation updates on a 62 Hz schedule
void OnRiotTick(ub::ScriptCall& c) {
    if (g_offRiotTickDt < 0) { c.original(); return; }
    float dt = c.local<float>(g_offRiotTickDt);
    int steps = g_riotAcc.get(c.self).step(dt);
    if (steps == 0) {
        bool prev = g_skipRiotFormation;
        g_skipRiotFormation = true;
        c.original();
        g_skipRiotFormation = prev;
        return;
    }
    c.original();
}
void OnRiotSwitchFormation(ub::ScriptCall& c) {
    if (g_skipRiotFormation) return;
    c.original();
}
void OnRiotUpdateFormation(ub::ScriptCall& c) {
    if (g_skipRiotFormation) return;
    c.original();
}

// F05: TdAIController.NotifyBump 0.01 s push-throttle timer -> 1 stock tick
void OnAINotifyBump(ub::ScriptCall& c) {
    bool prev = g_inNotifyBump;
    g_inNotifyBump = true;
    c.original();
    g_inNotifyBump = prev;
}

void __fastcall HookSetTimer(void* actor, void* edx, float rate, uint32_t bLoop, int nameIdx, int nameNum, void* obj) {
    if (g_inNotifyBump && bLoop == 0 && std::fabs(rate - 0.01f) < 1e-5f) {
        rate = kStockTimer01;
    }
    oSetTimer(actor, edx, rate, bLoop, nameIdx, nameNum, obj);
}

// F06: TdAIController.Tick UpdatePathInFrames frame counter -> time delay
void OnAIControllerTick(ub::ScriptCall& c) {
    if (g_offAITickDt < 0 || g_offUpdatePathInFrames < 0) { c.original(); return; }
    float dt = c.local<float>(g_offAITickDt);
    int& frames = c.field<int>(g_offUpdatePathInFrames);
    double* existing = g_updatePathDelay.find(c.self);
    if (frames > 0 || (existing && *existing > 0.0)) {
        double& delay = existing ? *existing : g_updatePathDelay.get(c.self);
        StepFrameDelayPre(delay, frames, dt);
    }
    c.original();
    if (frames > 0) {
        double& delay = g_updatePathDelay.get(c.self);
        StepFrameDelayPost(delay, frames, dt);
    }
}

// F08 & F13 Cat 6: Sleep(0.01) polling yields on TdAIController subclasses -> 1 stock tick
void __fastcall HookSleepInner(void* actor, void* edx, float secs) {
    if (g_clsTdAIController && std::fabs(secs - 0.01f) < 1e-5f && ub::IsA(actor, g_clsTdAIController)) {
        secs = kStockTimer01;
    }
    oSleepInner(actor, edx, secs);
}

// F09: TdMove_BotStop SetMoveTimer(0.01, false, 'CheckFalling') -> 1 stock tick
void OnMoveSetMoveTimer(ub::ScriptCall& c) {
    if (g_clsTdMoveBotStop && g_offMoveTimerTime >= 0 && ub::IsA(c.self, g_clsTdMoveBotStop)) {
        float& t = c.local<float>(g_offMoveTimerTime);
        if (std::fabs(t - 0.01f) < 1e-5f) t = kStockTimer01;
    }
    c.original();
}

// F12: TdBotPawn.CheckFire 1-stock-tick delay after AskToBurst()
void OnBotCheckFire(ub::ScriptCall& c) {
    if (!ValidBool(g_bBotBurstWait) || !ValidBool(g_bBotNewBurst) || g_offBotThisTick < 0) {
        c.original();
        return;
    }
    bool burstWait = GetBool(c.self, g_bBotBurstWait);
    bool newBurst = GetBool(c.self, g_bBotNewBurst);
    float dt = c.field<float>(g_offBotThisTick);
    double* existing = g_burstDelay.find(c.self);
    if (existing || newBurst) {
        double& delay = existing ? *existing : g_burstDelay.get(c.self);
        if (!StepBurstDelayPre(delay, burstWait, newBurst, dt)) return;
        c.original();
        if (!burstWait && newBurst && !GetBool(c.self, g_bBotNewBurst)) {
            delay = (double)kStockTimer01;
        }
        return;
    }
    c.original();
}

// F15: TdTimeTrialHUD.DrawStarRating fractional alpha accumulation
void OnHUDDrawStarRating(ub::ScriptCall& c) {
    if (g_offHUDRenderDelta < 0 || g_offHUDStarFadeTime < 0 || g_offHUDStarDoneAlpha < 0 || g_offHUDStarFailAlpha < 0) {
        c.original();
        return;
    }
    if (g_hudFade.hud != c.self) g_hudFade = { c.self, 0.0 };
    float& rdt = c.field<float>(g_offHUDRenderDelta);
    float saved = rdt;
    rdt = StarFadeEffectiveDt(g_hudFade.starAcc, saved,
        c.field<float>(g_offHUDStarFadeTime),
        c.field<float>(g_offHUDStarDoneAlpha),
        c.field<float>(g_offHUDStarFailAlpha));
    c.original();
    rdt = saved;
}

// F16: TdGhostPawnBase.RotateSmooth exact exponential decay + fractional yaw accumulator
void OnGhostRotateSmooth(ub::ScriptCall& c) {
    if (g_offActorRot < 0 || g_offGhostSmoothYaw < 0 || g_offGhostTargetYaw < 0 || g_offGhostRotateDt < 0) {
        c.original();
        return;
    }
    int rotYaw = ub::At<int>(c.self, g_offActorRot + 4); // Rotator.Yaw
    int& smoothYaw = c.field<int>(g_offGhostSmoothYaw);
    int& targetYaw = c.field<int>(g_offGhostTargetYaw);
    float& dt = c.local<float>(g_offGhostRotateDt);

    GhostYawState& st = g_ghostYaw.get(c.self);
    int newTarget = targetYaw;
    int newSmooth = GhostRotateSmoothStep(rotYaw, smoothYaw, newTarget, st.yawF, st.init, dt);

    smoothYaw = newSmooth;
    float savedDt = dt;
    dt = 0.0f;
    c.original();
    dt = savedDt;
    targetYaw = newTarget;
}

// F17: ACrowdAgent::TickSpecial (0x00FC0240) 62 Hz schedule for AwareUpdateFrameCount & ConformTraceFrameCount
void __fastcall HookCrowdTick(void* agent, void* edx, float dt) {
    if (g_offCrowdSpawner < 0 || g_offCrowdInterpZ < 0 || g_offCrowdConformCnt < 0 ||
        g_offCrowdAwareCnt < 0 || g_offSpawnerConformInterval < 0) {
        oCrowdTick(agent, edx, dt);
        return;
    }
    void* spawner = ub::At<void*>(agent, g_offCrowdSpawner);
    if (!spawner) { oCrowdTick(agent, edx, dt); return; }

    float clampedDt = dt > 0.033f ? 0.033f : dt;
    int steps = g_crowdAcc.get(agent).step(clampedDt);

    int& awareCnt = ub::At<int>(agent, g_offCrowdAwareCnt);
    int& conformCnt = ub::At<int>(agent, g_offCrowdConformCnt);
    float& interpZ = ub::At<float>(agent, g_offCrowdInterpZ);

    if (steps == 0) {
        --awareCnt;
        --conformCnt;
        if (g_smoothCrowdZ) {
            oCrowdTick(agent, edx, dt);
            return;
        }
        float savedZ = interpZ;
        interpZ = 0.0f;
        oCrowdTick(agent, edx, dt);
        interpZ = savedZ;
        return;
    }
    if (steps > 1) {
        int conformInterval = ub::At<int>(spawner, g_offSpawnerConformInterval);
        int awareInterval = g_offSpawnerAwareInterval >= 0 ? ub::At<int>(spawner, g_offSpawnerAwareInterval) : 0;
        int preAware = awareCnt, preConform = conformCnt;
        awareCnt += steps - 1;
        conformCnt += steps - 1;
        bool willTriggerConform = conformInterval > 0 && conformCnt + 1 >= conformInterval;
        float savedZ = interpZ;
        if (!g_smoothCrowdZ && !willTriggerConform) interpZ = savedZ * (float)steps;
        oCrowdTick(agent, edx, dt);
        if (!g_smoothCrowdZ && !willTriggerConform) interpZ = savedZ;
        if (awareInterval > 0 && preAware + steps > awareInterval && awareCnt == 0) {
            awareCnt = (preAware + steps) % awareInterval;
        }
        if (conformInterval > 0 && preConform + steps > conformInterval && conformCnt == 0) {
            conformCnt = (preConform + steps) % conformInterval;
        }
        return;
    }
    oCrowdTick(agent, edx, dt);
}

// F19: TdWeapon.SpawnTracerEffect subtracts 1/62 s instead of WorldInfo.DeltaSeconds
void OnWeaponSpawnTracer(ub::ScriptCall& c) {
    if (g_offActorWorldInfo < 0 || g_offWIDeltaSeconds < 0) { c.original(); return; }
    void* wi = ub::At<void*>(c.self, g_offActorWorldInfo);
    if (!wi) { c.original(); return; }
    float& wiDt = ub::At<float>(wi, g_offWIDeltaSeconds);
    float saved = wiDt;
    wiDt = (float)ub::kStockDt;
    c.original();
    wiDt = saved;
}

// Door/Head-stand: APawn::processLanded (0x00EFF5A0) for TdBotPawn. The player only needs the second guard: wedged where nobody can stand, the game
// pushes a little on every tick, throws the player up after 150 of them and kills after 300. That was 0.6 s at 500 Hz instead of 4.9.
void __fastcall HookProcessLanded(void* pawn, void* edx, float nx, float ny, float nz, void* hitActor, float remTime, int iters) {
    const bool bot = g_clsTdBotPawn && ub::IsA(pawn, g_clsTdBotPawn);
    if ((!bot && !(g_clsTdPlayerPawn && ub::IsA(pawn, g_clsTdPlayerPawn))) || g_offActorVel < 0 || g_offPawnFailedLanding < 0) {
        oProcessLanded(pawn, edx, nx, ny, nz, hitActor, remTime, iters);
        return;
    }
    float* vel = &ub::At<float>(pawn, g_offActorVel);
    // Guard 1: when JumpOffPawn launches a bot upward (Velocity.Z > 0), do not immediately re-land on a non-baseable pawn.
    if (bot && hitActor && g_clsPawn && ub::IsA(hitActor, g_clsPawn) &&
        (!ValidBool(g_bPawnCanBeBase) || !GetBool(hitActor, g_bPawnCanBeBase)) && vel[2] > 0.0f) {
        return;
    }
    // Guard 2: pace FailedLandingCount and its unscaled random horizontal jitter to 62 Hz.
    float dt = (float)ub::kStockDt;
    if (g_offActorWorldInfo >= 0 && g_offWIDeltaSeconds >= 0) {
        if (void* wi = ub::At<void*>(pawn, g_offActorWorldInfo)) dt = ub::At<float>(wi, g_offWIDeltaSeconds);
    }
    int& count = ub::At<int>(pawn, g_offPawnFailedLanding);
    int preCount = count;
    float preVx = vel[0], preVy = vel[1], preVz = vel[2];
    int steps = g_botFailLandAcc.get(pawn).step(dt);

    count = FailedLandingPrepare(preCount, steps);
    oProcessLanded(pawn, edx, nx, ny, nz, hitActor, remTime, iters);
    if (FailedLandingFinish(preCount, count, steps)) {
        vel[0] = preVx; vel[1] = preVy; vel[2] = preVz;
    }
}

// ---- module lifecycle

bool Early() {
    g_spread = ub::CfgBool("Smooth", "SpreadEnemyWork", true);
    g_smoothCrowdZ = ub::CfgBool("Rate", "SmoothTurning", true) && ub::CfgBool("Modules", "Turning", true);
    bool ok = true;
    ok &= ub::HookFn(0x012474B0, (void*)HookIsOkToUpdateVisibility, (void**)&oIsOkVis,
                     "\x8B\x81\xC4\x01\x00\x00", 6, "TdAIManager::IsOkToUpdateVisibility");
    ok &= ub::HookFn(0x00EF36F0, (void*)HookSetTimer, (void**)&oSetTimer,
                     "\xF6\x41\x3C\x08\x0F\x85\x54\x01\x00\x00", 10, "AActor::SetTimer");
    ok &= ub::HookFn(0x00EEDB50, (void*)HookSleepInner, (void**)&oSleepInner,
                     "\x8B\x41\x18\xF3\x0F\x10\x44\x24\x04", 9, "AActor::Sleep");
    ok &= ub::HookFn(0x00FC0240, (void*)HookCrowdTick, (void**)&oCrowdTick,
                     "\x8B\xC1\x8B\x88\xC0\x01\x00\x00", 8, "ACrowdAgent::TickSpecial");
    ok &= ub::HookFn(0x00EFF5A0, (void*)HookProcessLanded, (void**)&oProcessLanded,
                     "\x81\xEC\x98\x00\x00\x00", 6, "APawn::processLanded");
    return ok;
}

void Ready() {
    auto hook = [](const char* path, ub::ScriptHandler h) {
        if (!ub::HookScript(path, h)) ub::Log("ai: failed to hook %s", path);
    };

    // Classes
    void* clsActor       = ub::FindObject("Class", "Engine.Actor");
    g_clsPawn            = ub::FindObject("Class", "Engine.Pawn");
    void* clsWorldInfo   = ub::FindObject("Class", "Engine.WorldInfo");
    void* clsCrowdAgent  = ub::FindObject("Class", "Engine.CrowdAgent");
    void* clsCrowdSpawn  = ub::FindObject("Class", "Engine.SeqAct_CrowdSpawner");
    void* clsTTGame      = ub::FindObject("Class", "TdGame.TdSPTimeTrialGame");
    void* clsAIMgr       = ub::FindObject("Class", "TdGame.TdAIManager");
    g_clsTdAIController  = ub::FindObject("Class", "TdGame.TdAIController");
    g_clsTdMoveBotStop   = ub::FindObject("Class", "TdGame.TdMove_BotStop");
    void* clsBotPawn     = ub::FindObject("Class", "TdGame.TdBotPawn");
    g_clsTdBotPawn       = clsBotPawn;
    g_clsTdPlayerPawn    = ub::FindObject("Class", "TdGame.TdPlayerPawn");
    void* clsTTHUD       = ub::FindObject("Class", "TdGame.TdTimeTrialHUD");
    void* clsGhostPawn   = ub::FindObject("Class", "TdGame.TdGhostPawnBase");

    // Actor / Pawn / WorldInfo / CrowdAgent offsets
    if (clsActor) {
        g_offActorRot       = ub::FieldOffset(clsActor, "Rotation");
        g_offActorVel       = ub::FieldOffset(clsActor, "Velocity");
        g_offActorWorldInfo = ub::FieldOffset(clsActor, "WorldInfo");
    }
    if (g_clsPawn) {
        g_offPawnFailedLanding = ub::FieldOffset(g_clsPawn, "FailedLandingCount");
    }
    g_bPawnCanBeBase = FindBool("Engine.Pawn.bCanBeBaseForPawns");
    if (clsWorldInfo) {
        g_offWIDeltaSeconds = ub::FieldOffset(clsWorldInfo, "DeltaSeconds");
    }
    if (clsCrowdAgent) {
        g_offCrowdSpawner    = ub::FieldOffset(clsCrowdAgent, "Spawner");
        g_offCrowdInterpZ    = ub::FieldOffset(clsCrowdAgent, "InterpZTranslation");
        g_offCrowdConformCnt = ub::FieldOffset(clsCrowdAgent, "ConformTraceFrameCount");
        g_offCrowdAwareCnt   = ub::FieldOffset(clsCrowdAgent, "AwareUpdateFrameCount");
    }
    if (clsCrowdSpawn) {
        g_offSpawnerConformInterval = ub::FieldOffset(clsCrowdSpawn, "ConformTraceInterval");
        g_offSpawnerAwareInterval   = ub::FieldOffset(clsCrowdSpawn, "AwareUpdateInterval");
    }

    // F01
    if (clsTTGame) g_offTTPlayerDistance = ub::FieldOffset(clsTTGame, "PlayerDistance");
    if (g_offTTPlayerDistance >= 0) hook("TdGame.TdSPTimeTrialGame.RaceInProgress.Tick", OnTTRaceTick);

    // F02 & F07
    if (void* fn = ub::FindObject("Function", "TdGame.TdAI_Pursuit.PursuitMelee.Tick")) {
        g_offPursuitMeleeTickDt = ub::FieldOffset(fn, "DeltaTime");
    }
    if (g_offPursuitMeleeTickDt >= 0) {
        hook("TdGame.TdAI_Pursuit.PursuitMelee.Tick", OnPursuitMeleeTick);
        hook("TdGame.TdAI_Pursuit.TestMelee", OnPursuitTestMelee);
        hook("TdGame.TdAIController.UpdateMoveGoal", OnAIUpdateMoveGoal);
    }

    // F03
    if (clsAIMgr) {
        g_offAIMgrControllers = ub::FieldOffset(clsAIMgr, "AIControllers");
        g_offAIMgrVisIdx      = ub::FieldOffset(clsAIMgr, "UpdateVisibilityIndex");
    }
    if (void* fn = ub::FindObject("Function", "TdGame.TdAIManager.Tick")) {
        g_offAIMgrTickDt = ub::FieldOffset(fn, "DeltaTime");
    }
    if (g_offAIMgrTickDt >= 0) hook("TdGame.TdAIManager.Tick", OnAIManagerTick);

    // F04
    if (void* fn = ub::FindObject("Function", "TdGame.TdAI_Riot.Tick")) {
        g_offRiotTickDt = ub::FieldOffset(fn, "DeltaTime");
    }
    if (g_offRiotTickDt >= 0) {
        hook("TdGame.TdAI_Riot.Tick", OnRiotTick);
        hook("TdGame.TdAI_Riot.SwitchFormationPositions", OnRiotSwitchFormation);
        hook("TdGame.TdAI_Riot.UpdateShieldFormation", OnRiotUpdateFormation);
    }

    // F05
    hook("TdGame.TdAIController.NotifyBump", OnAINotifyBump);

    // F06
    if (g_clsTdAIController) {
        g_offUpdatePathInFrames = ub::FieldOffset(g_clsTdAIController, "UpdatePathInFrames");
    }
    if (void* fn = ub::FindObject("Function", "TdGame.TdAIController.Tick")) {
        g_offAITickDt = ub::FieldOffset(fn, "DeltaTime");
    }
    if (g_offAITickDt >= 0 && g_offUpdatePathInFrames >= 0) {
        hook("TdGame.TdAIController.Tick", OnAIControllerTick);
    }

    // F09
    if (void* fn = ub::FindObject("Function", "TdGame.TdMove.SetMoveTimer")) {
        g_offMoveTimerTime = ub::FieldOffset(fn, "Time");
    }
    if (g_clsTdMoveBotStop && g_offMoveTimerTime >= 0) {
        hook("TdGame.TdMove.SetMoveTimer", OnMoveSetMoveTimer);
    }

    // F12
    g_bBotBurstWait = FindBool("TdGame.TdBotPawn.bBurstWait");
    g_bBotNewBurst  = FindBool("TdGame.TdBotPawn.bNewBurst");
    if (clsBotPawn) g_offBotThisTick = ub::FieldOffset(clsBotPawn, "ThisTick");
    if (ValidBool(g_bBotBurstWait) && ValidBool(g_bBotNewBurst) && g_offBotThisTick >= 0) {
        hook("TdGame.TdBotPawn.CheckFire", OnBotCheckFire);
    }

    // F15
    if (clsTTHUD) {
        g_offHUDRenderDelta   = ub::FieldOffset(clsTTHUD, "RealTimeRenderDelta");
        g_offHUDStarFadeTime  = ub::FieldOffset(clsTTHUD, "StarFadeTime");
        g_offHUDStarDoneAlpha = ub::FieldOffset(clsTTHUD, "StarCompletedAlpha");
        g_offHUDStarFailAlpha = ub::FieldOffset(clsTTHUD, "StarFailedAlpha");
    }
    if (g_offHUDRenderDelta >= 0) {
        if (g_offHUDStarFadeTime >= 0 && g_offHUDStarDoneAlpha >= 0 && g_offHUDStarFailAlpha >= 0) {
            hook("TdGame.TdTimeTrialHUD.DrawStarRating", OnHUDDrawStarRating);
        }
    }

    // F16
    if (clsGhostPawn) {
        g_offGhostSmoothYaw = ub::FieldOffset(clsGhostPawn, "SmoothYaw");
        g_offGhostTargetYaw = ub::FieldOffset(clsGhostPawn, "TargetYaw");
    }
    if (void* fn = ub::FindObject("Function", "TdGame.TdGhostPawnBase.RotateSmooth")) {
        g_offGhostRotateDt = ub::FieldOffset(fn, "DeltaTime");
    }
    if (g_offActorRot >= 0 && g_offGhostSmoothYaw >= 0 && g_offGhostTargetYaw >= 0 && g_offGhostRotateDt >= 0) {
        hook("TdGame.TdGhostPawnBase.RotateSmooth", OnGhostRotateSmooth);
    }

    // F19
    if (g_offActorWorldInfo >= 0 && g_offWIDeltaSeconds >= 0) {
        hook("TdGame.TdWeapon.SpawnTracerEffect", OnWeaponSpawnTracer);
    }

    ub::Log("ai: rate-independence hooks installed");
}

} // namespace
UB_MODULE(ai, "AI", Early, Ready, nullptr, nullptr);
