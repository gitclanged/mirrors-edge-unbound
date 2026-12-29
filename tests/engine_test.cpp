// Exercise the same formulas and x86 call sites as the DLL, without the game.
#include "../src/rate/engine.cpp"
#include "../src/rate/loading.cpp"
#include <cstdio>

namespace ub {
ModuleReg::ModuleReg(Module*) {}
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchBytes(uintptr_t, const void*, const void*, size_t, const char*) { return true; }
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool HookScript(const char*, ScriptHandler) { return false; }
void Log(const char*, ...) {}
double now;
double Now() { return now; }
float progressDelta, streakDelta, streakWeight;
void ScriptCall::original() {
    if (f.locals) {
        streakDelta = local<float>(deltaParam);
        streakWeight = field<Vec>(direction).x;
    } else progressDelta = field<float>(renderDt);
    done = true;
}
}

static int failures, checks, hz;
static void Check(const char* name, double got, double want, double tolerance = 0) {
    ++checks;
    if (!(std::abs(got - want) <= tolerance)) {
        ++failures;
        printf("FAIL %d Hz %s got %.9g expected %.9g\n", hz, name, got, want);
    }
}

static float offered;
static int __fastcall FakePackage(void*, void*, int, float seconds) { offered = seconds; return 1; }
static void LoadingTest(float dt) {
    wallDt = dt;
    ub::Shared().inStep = true;
    Check("world dt", WorldDt(), reference);
    Check("purge per world tick", Slice{}.allowance(.002, PurgeDt()), .002, 1e-10);
    Check("high priority per world tick", Slice{}.allowance(.020, WorldDt()), .020, 1e-10);
    alignas(int) char w[0x248]{};
    auto& ticksLeft = ub::At<int>(w, 0x244);
    ticksLeft = 3;
    for (int remaining=2; remaining>=0; --remaining) {
        Volumes(w, nullptr, nullptr);
        Check("volume world ticks", ticksLeft, remaining);
    }
    volume = {};
    engine62::stepDt=.3f;
    Check("long world dt", WorldDt(), .3f);
    Check("purge after a long step", Slice{}.allowance(.002, PurgeDt()), .002 / 30 / reference, 1e-9);
    if (!engine62::longStep()) std::abort();
    engine62::stepDt=engine62::step;
    ub::Shared().inStep = false;
    Check("normal world dt", WorldDt(), dt);
    wallDt = 0;
    for (double stock : {.005, .002}) {
        Slice budget{};
        double sum = 0;
        for (int i = 0; i < hz; ++i) {
            double available = budget.allowance(stock, dt);
            sum += available;
            budget.charge(available, available, stock);
        }
        Check("total slice", sum, 62*stock, 1e-6);
        double one = budget.allowance(stock, dt);
        budget.charge(one, 1.5*one, stock);
        Check("pay overrun", budget.allowance(stock, dt), .5*one, 1e-8);
    }
    Streaming level{&level, 0};
    double total = 0;
    int skipped = 0;
    for (int i = 0; i < hz * 11; ++i) {
        level.elapsed += dt;
        if (level.resume(dt) || skipped == 10) {
            double used = dt * .007 / h;
            double allowance = level.limit(dt, used);
            if (dt * Streaming::combined <= .001 && used + allowance > .00100001)
                Check("combined loading", used + allowance, .001, .00000001);
            total += allowance;
            level.elapsed = std::max(0., level.elapsed - allowance/Streaming::share);
            skipped = 0;
        } else ++skipped;
    }
    Check("level slices including pending credit", total + level.grant(dt), 62*.005, 1e-6);
    VolumeDelay delay{};
    int count = 3, frames = 0;
    while (count && frames < hz) { count = delay.advance(&delay, count, dt); ++frames; }
    Check("volume skip", frames, std::ceil(3.0*h/dt));
    PurgeClock timer{};
    float age = 0;
    for (int i = 0; i < 60*hz; ++i) age = timer.step(&timer, age, dt);
    Check("purge interval", age, 60, .00001);
    Check("purge reset", timer.step(&timer, 0, dt), dt);

    packageTick = FakePackage;
    deadline = 1 + .005 * dt/h;
    ub::now = (1 + deadline)/2;
    Package(nullptr, nullptr, 1, .02f);
    Check("second package shares deadline", offered, deadline - ub::now, 1e-8);
    ub::now = deadline;
    Check("expired queue remains pending", Package(nullptr, nullptr, 1, .005f), 0);
    Check("flush ignores deadline", Package(nullptr, nullptr, 0, 0), 1);
    deadline = 0;
}

// A stand-in for the engine switch callback. The original sends one signal
// on the update after expiry and resets the timer on that update.
static int signals;
static int __fastcall SwitchStub(void* self, void*, float dt) {
    float& left = ub::At<float>(self, 0xF8);
    if (left > 0) left -= dt;
    else { ++signals; left = .05f; }
    return 0;
}
static void SwitchTest(float dt) {
    int action[64]{};
    ub::At<float>(action, 0xF8) = .05f;
    signals = 0;
    for (int i = 0; i < 62*10; ++i) SwitchStub(action, nullptr, h);
    int stock = signals;
    ub::At<float>(action, 0xF8) = .05f;
    signals = 0;
    updateSwitch = SwitchStub;
    for (int i = 0; i < hz*10; ++i) DelaySwitch(action, nullptr, dt);
    Check("DelaySwitch outputs", signals, stock, hz == 62 ? 0 : 1);
}

// Synthetic frames check register and stack offsets, including roll reload
// and the third stack argument in the particle spawn module.
static int actor[128], pitch, yaw, roll, reload;
static float interval, particle, threshold, history;
static float lifespan, playback, purgeAge, cameraRatio, ownerTime;
// EBP points to the synthetic particle/clock call frame. The stock particle
// multiply must leave ZF set and retain the pre-dilation dt for FixedTime.
__declspec(naked) static void ClockSites() {
    __asm {
        push ebp
        push esi
        push edi
        sub esp, 40h
        lea esi, actor
        mov edi, esi
        lea ebp, [esp + 18h]
        movss xmm0, interval
        movss [ebp + 8], xmm0
        movss [ebp + 14h], xmm0
        movss [esp + 0Ch], xmm0
        movss [esp + 8], xmm0
        call PurgeTimeSite
        movss purgeAge, xmm0
        call LifeSite
        movss lifespan, xmm0
        call PlaybackSite
        movss playback, xmm0
        movss xmm2, interval
        call CameraSite
        movss cameraRatio, xmm2
        movss xmm0, [esi + 0E8h]
        xor eax, eax
        call ParticleTime
        jnz lostFlags
        movss ownerTime, xmm0
        lea eax, actor
        call FixedTime
        movss particle, xmm0
    lostFlags:
        add esp, 40h
        pop edi
        pop esi
        pop ebp
        ret
    }
}
static void Sites() {
    __asm {
        lea edi, actor
        sub esp, 40h
        movss xmm0, interval
        call TurnSite
        mov pitch, eax
        mov yaw, ecx
        mov roll, edx
        mov eax, [esp + 10h]
        mov reload, eax
        lea esi, actor
        movss xmm0, [esi + 7ch]
        movss xmm1, interval
        movss [esp + 34h], xmm1
        call MovementThreshold
        movss threshold, xmm0
        movss xmm0, [esi + 44h]
        movss xmm1, interval
        call HistoryScale
        movss history, xmm0
        add esp, 40h
    }
}
static void MovementTest(float dt) {
    ub::At<int>(actor, 0x178) = 300;
    ub::At<int>(actor, 0x17C) = -310;
    ub::At<int>(actor, 0x180) = 62;
    ub::At<float>(actor, 0x7C) = .1f;
    ub::At<float>(actor, 0x58) = 50;
    ub::At<float>(actor, 0x44) = 1;
    ub::At<float>(actor, 0xE8) = .25f;
    ub::At<float>(actor, 0xA0) = 1;
    ub::At<float>(actor, 0x104) = 10;
    ub::At<float>(actor, 0x184) = 3;
    interval = dt;
    ClockSites();
    Check("lifespan site", lifespan, 1-dt);
    Check("playback site", playback, 10+dt);
    Check("purge clock site", purgeAge, 3+dt);
    Check("camera site", cameraRatio, CameraRatio(dt, .25f, dt));
    Check("owner dilation and flags", ownerTime, .25f*dt);
    int x = 0, y = 0, z = 0;
    Check("fixed time ignores dilation", particle, 62*dt);
    // The inline assembly invokes the DLL's naked sites, which use volatile
    // XMM registers. Keep the running sum in memory across this test shim.
    volatile double sum = 0;
    for (int i = 0; i < hz; ++i) {
        Sites();
        x += pitch; y += yaw; z += roll;
        sum = sum + particle;
        if (roll != reload) Check("roll reload", reload, roll);
    }
    Check("pitch", x, 62*(int)(300*h));
    Check("yaw", y, 62*(int)(-310*h));
    Check("roll", z, 62*(int)(62*h));
    Check("particle time", sum, 62, 1e-5);
    Check("movement threshold", threshold/dt, 5/h, .001);
    Check("history scale", history*dt, 1.0/30, 1e-7);

    Motion m{};
    Vec from{65536,0,0}, v{};
    for (int i = 1; i <= hz; ++i) {
        Vec to{(float)(65536 + 124.0*i/hz), 0, 0};
        v = m.velocity(from, to, dt);
        from = to;
    }
    Check("resolved base speed", v.x, 124, .01);
    m = {};
    from = {65536,0,0};
    for (int i = 1; i <= hz; ++i) {
        Vec to{(float)(65536 + 3.875*i/hz), 0, 0};
        v = m.velocity(from, to, dt);
        from = to;
    }
    Check("subpixel displacement", v.x, 3.875, .001);
}

static void VisualTest(float dt) {
    float lengths[] = {.06f, .25f, 1};
    float remaining[] = {.06f, .25f, 1};
    float* phases[] = {remaining, remaining + 1, remaining + 2};
    int stockSteps = 0;
    for (float duration : lengths)
        while (duration > 0) { duration -= h; ++stockSteps; }
    HudPhases hud{};
    int steps = 0;
    while (remaining[2] > 0 && steps < hz*2) {
        hud.advance(phases, lengths, dt);
        ++steps;
    }
    Check("HUD phases", steps, stockSteps * (double)hz/62., 1);
    float delay = .06f;
    Phase wait{};
    double after = 0;
    for (int i = 0; i < hz; ++i) after += delay > 0 ? wait.advance(delay, dt) : dt;
    Check("recovery delay carry", after, 1 - 4*h, 1e-6);
    float stock = 1, value = 1;
    Recovery r{};
    for (int i = 1; i <= 10; ++i) {
        if (stock > 0) stock -= std::max(15*stock*h, .05f);
        if (i%2 == 0) {
            for (int j = 0; j < hz/31; ++j)
                if (value > 0) value = r.advance(value, 15, .05f, dt);
            Check("recoil", value, stock, .00001);
        }
    }
    int kicks = 0;
    for (int i = 0; i < 32768; ++i) {
        int rollValue = BalanceRoll(i, dt) % 10;
        if (rollValue == 1 || rollValue == 2) ++kicks;
    }
    Check("balance kicks per second", hz*kicks/32768., 12.4, .13);
    double p = KickChance(dt);
    Check("balance mean", std::pow(p+(1-p)*MissScale(dt)*(1-.5*dt), hz), std::pow(1-.4*h, 62), 1e-6);
    Fade alpha{};
    int amount = 0;
    for (int i = 0; i < 10*hz/62; ++i) amount += alpha.step(80, .18f, dt);
    Check("checkpoint alpha", amount, 10*(int)(h/.18f*80));
    double ratio = .9 * DirectionScale(dt);
    Check("direction retention", std::pow(ratio/(ratio+.1), hz), std::pow(.9,62), 1e-6);
    float params[] = {dt};
    float fields[] = {dt, 60, 140, .18f, 1, 0, 0, 0, .34f};
    ub::Frame frame{};
    ub::ScriptCall draw{fields, frame, nullptr, false};
    renderDt = 0; lowAlpha = 4; highAlpha = 8; fadeTime = 12;
    int drawn = 0;
    for (int i = 0; i < hz; ++i) {
        draw.done = false;
        Progress(draw);
        drawn += (int)(ub::progressDelta/.18f*80);
    }
    Check("script alpha", drawn, 62*7);
    Check("render dt restored", fields[0], dt);
    deltaParam = 0; direction = 16; emitter = 28; streakFade = 32;
    ub::At<void*>(fields, emitter) = fields;
    frame.locals = (uint8_t*)params;
    ub::ScriptCall streak{fields, frame, nullptr, false};
    Streak(streak);
    Check("streak weight", ub::streakWeight, DirectionScale(dt), 1e-5);
    Check("streak strength", std::pow(1.0-ub::streakDelta/.34f, hz), std::pow(1.0-h/.34f, 62), .00001);
    Check("script dt restored", params[0], dt);
    float left = .06f, camera = 0, target = 0;
    while (left > 0) { target = left/.06f; left -= h; }
    left = .06f;
    while (left > 0) { camera = CameraRatio(left, .06f, dt); left -= dt; }
    Check("held fade", camera, target, 1e-5);
    Clock age{};
    float cur = 3600;
    for (int i = 0; i < hz; ++i) cur = age.advance(cur, dt);
    Check("clock precision", cur, 3601);
    Grace grace{};
    grace.keep(&grace, 1, 1, 0);
    Check("grace through 60 ticks", grace.keep(&grace, hz*60/62+1, 1, 60.0*dt*hz/62), 1);
    Check("grace expires", grace.keep(&grace, hz+1, 1, 1), 0);
}

int main() {
    for (int rate : {31, 62, 124, 496, 992, 3968}) {
        hz = rate;
        float dt = 1.f/hz;
        LoadingTest(dt);
        SwitchTest(dt);
        MovementTest(dt);
        VisualTest(dt);
        printf("engine %d Hz checked\n", hz);
    }
    interval = 0;
    Sites();
    Check("repeated timestamp", history, 1);
    printf("engine: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
