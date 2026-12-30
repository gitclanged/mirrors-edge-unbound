// Offline tests for src/phys/effects.cpp: the effects clock at many frame rates, time kept while a step is late, and the picture of a body between steps.
#include "../src/phys/effects.cpp"
#include <cstdio>
#include <vector>
void __fastcall engine62::scene::Primitive(void*,void*,void*) {}
namespace ub {
ModuleReg::ModuleReg(Module*) {}
uintptr_t refused, mismatch;
unsigned installed;
bool Same(uintptr_t at, const void*, size_t, const char*) { return at != mismatch; }
bool HookFn(uintptr_t address, void*, void**, const char*, size_t, const char*) {
    if (address == 0x145E5D0) ++installed;
    return address != refused;
}
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { return true; }
void Log(const char*, ...) {}
float CfgFloat(const char*, const char*, float def) { return def; }
bool CfgBool(const char*, const char*, bool def) { return def; }
bool RegisterMenuSetting(const char*, const char*, void (*)(const char*)) { return true; }
double Now() { return 0; }
}
int checks, fails;
void Check(const char* what, double hz, double got, double want, double tol) {
    ++checks; if (!(std::fabs(got - want) <= tol)) { ++fails; printf("FAIL %-46s %6.0f Hz  got %10.4f want %10.4f\n", what, hz, got, want); }
}
// The original particle clock (0xF8EDD0): n is the count of the previous physics step, and time beyond n steps is dropped.
struct OldClock { float kept = 0; float Frame(float dt, int n) { float p = n / 62.0f; kept += std::min(dt, p); if (kept < p) return 0; kept -= p; return p; } };
// The stricter of two possible readings of PhysX: nothing until n steps are due, then exactly n.
struct Engine { double have = 0; int done = 0, frames = 0, without = 0, most = 0; void Frame(double dt, int n) { have += dt; ++frames; if (have * 62 >= n - 1e-4) { have -= n / 62.0; done += n; most = std::max(most, n); } else ++without; } };

int main() {
    for (unsigned site : {0x145E5D0, 0x145CF70, 0x14715E0, 0x145E700, 0x145D090, 0x146C520,
                          0x145E830, 0x145D1D0, 0x1468570, 0x145C470, 0xAC2DA0, 0xABF610, 0xAC4E30, 0}) {
        if (site && site != 0xAC4E30) {
            ub::mismatch = site;
            ub::installed = ub::refused = 0;
            Early();
            Check("preflight fails before the first change", site, ub::installed || g_buffered || g_async, 0, 0);
            ub::mismatch = 0;
        }
        ub::refused = site;
        Early();
        Check("buffering needs every safety hook", site, g_buffered, !site, 0);
        Check("async needs every safety hook", site, g_async, !site, 0);
    }
    for (float hz : {20.f,30.f,60.f,75.f,144.f,1000.f}) for (float rate : {62.f,125.f,250.f,0.f}) {
        alignas(4) char info[kTimings + 5 * sizeof(Timing)]{};
        auto& t = ub::At<Timing>(info, kTimings + 2 * sizeof(Timing));
        t = {0, .02f, 1};
        g_rate = rate; g_due = 0;
        float kept = 0;
        double age = 0, simulated = 0, balance = 0;
        for (int i = 0; i < int(10 * hz); ++i) {
            float dt = 1 / hz;
            if (!rate) t = {0, .02f, 1};
            SetSteps(info, dt);
            age += Whole(kept, dt, rate);
            const double request = t.step * t.maxSteps;
            if (rate) {
                balance += dt;
                if (balance + 1e-6 >= request) { simulated += request; balance -= request; }
            } else simulated += std::min(double(dt), request);
        }
        Check("particle seconds", hz, age, 10, .02);
        Check("solver seconds", hz, simulated, 10, .02);
    }
    for (double hz : { 20.0, 30.0, 31.0, 45.0, 62.0, 100.0, 144.0, 500.0, 1000.0, 2000.0, 3968.0 }) {
        Engine e; float due = 0; const int frames = (int)(20 * hz);
        for (int i = 0; i < frames; ++i) e.Frame(1 / hz, StepsDue(due, (float)(1 / hz), 62));
        Check("62 steps a second", hz, e.done / 20.0, 62, 0.25);
        if (hz < 60) Check("slow frames: every one gets a step", hz, e.without, 0, 1);
        if (hz > 63) Check("fast frames: one step at a time", hz, e.most, 1, 0);
        // Every fifth step is late by 13 ms, like at a shattering window.
        Engine late; due = 0; float owed = 0; double until = 0; int n = 0; const float dt = (float)(1 / hz); double handed = 0;
        for (int i = 0; i < frames; ++i) {
            if (i * (double)dt < until) { owed = Owe(owed, dt, 0.1f); continue; }
            float step = dt + owed; owed = 0; Check("rigid bodies lose no time", hz, step <= 0.1f + 1e-6f, 1, 0); handed += step;
            int before = late.done; late.Frame(step, StepsDue(due, step, 62)); if (late.done > before && ++n % 5 == 0) until = i * (double)dt + 0.013;
        }
        Check("late steps: still 62 a second", hz, late.done / 20.0, 62, 0.4); Check("late steps: all time handed on", hz, handed, 20, 0.11);
    }
    double oldWorst = 1;
    for (double hz : { 16.0, 20.0, 25.0, 30.0, 40.0, 45.0, 50.0, 55.0, 60.0, 61.5, 62.0, 75.0, 144.0, 500.0, 1000.0, 2000.0, 3968.0 }) for (double uneven : { 0.0, 0.1 }) {
        float kept = 0, due = 0; OldClock old; int n = 1, still = 0, differs = 0; double time = 0, ours = 0, stock = 0; const int frames = (int)(60 * hz);
        for (int i = 0; i < frames; ++i) {
            const float dt = (float)((1 + uneven * std::sin(i * 2.4)) / hz), h = Whole(kept, dt, 62), o = old.Frame(dt, n);
            time += dt; ours += h; stock += o; still += h == 0; differs += std::fabs(h - o) > 1e-6f; n = StepsDue(due, dt, 62);
        }
        Check("pieces age in real time", hz, ours / time, 1, hz < 17 ? 0.03 : 0.002); oldWorst = std::min(oldWorst, stock / time);
        if (hz * (1 + uneven) < 60) Check("slow frames: pieces move in every one", hz, still, 0, 1);
        if (hz > 70) { Check("fast frames: as many steps as the original clock", hz, ours, stock, 1.01 / 62); Check("fast frames: at the same time, but for ties", hz, (double)differs / frames, 0, 0.03); }
    }
    Check("the original clock was too slow", 0, oldWorst < 0.9, 1, 0);
    { float kept = 0; Check("a long halt gives four steps", 0, Whole(kept, 3, 62), 4 / 62.0, 1e-6); Check("and keeps one at most", 0, kept <= 1 / 62.0f + 1e-6f, 1, 0); Check("no time, no step", 0, Whole(kept = 0, 0, 62), 0, 0); }
    { float due = 0; StepsDue(due, 3.0f, 62); Check("a long halt is not made up for", 0, due <= 1 / 62.0f + 1e-6f, 1, 0); Check("then one by one", 0, StepsDue(due, 0.002f, 62), 1, 0); }

    // A step of 0.12 s, as with 8,000 shards in an office. No frame waits for it, one long frame starts no chain of them, and no step gets more than its limit.
    for (float dt : { 0.0005f, 0.002f, 0.016f, 0.06f, 0.15f }) {
        float owed = 0, most = 0; for (double t = 0; t < 0.12; t += dt) { owed = Owe(owed, dt, 0.1f); most = std::max(most, owed); }
        Check("very late step: within the limit", dt, owed + std::min(dt, 0.1f) <= 0.1f + 1e-6f && owed >= 0, 1, 0);
        if (dt <= 0.016f) Check("very late step: keeps what it can", dt, owed, 0.1f - dt, dt);
        const float before = owed; Check("a long frame takes nothing back", dt, Owe(owed, 0.2f, 0.1f), before, 0);
    }
    // Late effects: only a step of the game itself waits, and only a moment.
    for (bool worldStep : { false, true }) for (double ready : { 0.0, 0.0005, 0.01 }) {
        double t = 0; auto now = [&] { return t += 0.0001; }; bool done = Done([&] { return t >= ready; }, now, worldStep);
        Check("late effects: ready in time", 0, done, ready == 0 || (worldStep && ready < kMoment), 0); Check("late effects: a moment at most", 0, t <= (worldStep ? kMoment + 0.0003 : 0), 1, 0);
    }

    // An emitter that waits for a step gets the time it missed once, and only for the step right after.
    {
        Pauses<2> p; char a, b, c; const float t = 1 / 62.0f;
        Check("paused emitter: counted once", 0, p.Add(&a, t, 7) + p.Add(&a, 0, 7) + p.Add(&a, t, 7), 1, 0); p.Add(&b, t, 7); p.Add(&c, t, 7);
        Check("paused emitter: time adds up", 0, p.Take(&a, 8), 2 * t, 1e-6); Check("paused emitter: once", 0, p.Take(&a, 8), 0, 0);
        Check("no room: only the time is lost", 0, p.Take(&c, 8), 0, 0); Check("an old pause does not count", 0, p.Take(&b, 9), 0, 0);
        p.Add(&a, t, 7); p.Add(&b, t, 7); p.Add(&c, t, 12); Check("old entries make room", 0, p.Take(&c, 13), t, 1e-6);
    }
    for (int missed = 0; missed <= 6; ++missed) Check("missed time: whole, but below the shortest effect", 0, MadeUp(1 / 62.0f, missed / 62.0f), std::min(missed + 1, 5) / 62.0f, 1e-6);
    Check("a long step stays as it is", 0, MadeUp(0.3f, 0) + MadeUp(0.3f, 0.02f), 0.6, 1e-6);
    // The original limits are 1 step of 0.02 s for particles, 2 for cloth. A late step may be two.
    for (int skips = 1; skips <= 5; ++skips) {
        const float dt = (skips + 1) / 62.0f;
        Check("late step: two, not more", 0, StepsOwed(1, 0.02f, dt), 2, 0); Check("not fewer than the original", 0, StepsOwed(3, 0.02f, dt), 3, 0);
    }
    Check("one step late loses no time", 0, 2 * 0.02f >= 2 / 62.0f, 1, 0); Check("fast frames: one step is enough", 0, StepsOwed(1, 0.02f, 0.012f), 1, 0);
    Check("no owed time, no change", 0, StepsOwed(1, 0.02f, 1 / 62.0f), 1, 0); Check("no step length, no change", 0, StepsOwed(2, 0, 0.05f), 2, 0);
    // A window's effect changes its detail level. Bursts at 0, 0 and 0.05 s; the emitter's time is still 0, or 0.02 s.
    for (float now : { 0.0f, 0.02f }) for (bool updated : { false, true }) {
        alignas(4) char emitter[0x110] = {}, detail[0x60] = {}, spawn[0xA0] = {}, bursts[36] = {}; int fired[2][3] = {}; List lists[2] = { { (char*)fired[0], 3, 3 }, { (char*)fired[1], 3, 3 } };
        *(float*)(bursts + 32) = 0.05f; ub::At<List>(spawn, 0x94) = { bursts, 3, 3 }; ub::At<char*>(detail, 0x5C) = spawn; ub::At<char*>(emitter, 0x10) = detail;
        ub::At<List*>(emitter, 0x100) = lists; ub::At<int>(emitter, 0x104) = 2; ub::At<float>(emitter, 0xD4) = now;
        if (updated) fired[0][0] = fired[0][1] = 1;
        const bool had = HasFired(emitter); ub::At<int>(emitter, 0x0C) = 1; if (had) MarkFired(emitter);
        Check("new detail level: no burst again", now, fired[1][0] + fired[1][1], updated ? 2 : 0, 0); Check("new detail level: later bursts still come", now, fired[1][2], 0, 0);
    }
    // Living sparks die while new ones wait at the end of the list. The original then swaps the dead one with the last and shortens the list.
    for (int waiting : { 0, 1, 3 }) for (int dead = 0; dead < 5; ++dead) {
        uint16_t list[8] = { 0, 1, 2, 3, 4, 100, 101, 102 }; int count = 5 + waiting, i = KeepOrder(list, count, waiting, dead);
        std::swap(list[i], list[count - 1]); --count; int living = 0, fresh = 0, gone = 0;
        for (int k = 0; k < 4; ++k) living += list[k] < 100 && list[k] != dead; for (int k = 4; k < count; ++k) fresh += list[k] >= 100; gone = list[count] == dead;
        Check("a spark dies: the living stay in front", 0, living, 4, 0); Check("a spark dies: the waiting stay at the end", 0, fresh, waiting, 0); Check("a spark dies: the right one", 0, gone, 1, 0);
    }

    // A chunk of glass at (100, 200, 300), 10 units off its actor's origin, that flies and turns once around z in a second.
    const float speed[3] = { 100, 0, -50 }, spin[3] = { 0, 0, 6.2831853f }; const float quarter = 0.25f;
    float m[16] = { 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 90, 200, 300, 1 }, c[3] = { 100, 200, 300 }; MoveOn(m, c, speed, spin, quarter);
    Check("center flies", 0, c[0], 125, 1e-3); Check("center falls", 0, c[2], 287.5, 1e-3);
    Check("origin turns around the center", 0, m[12], 125, 1e-3); Check("origin turns, y", 0, m[13], 190, 1e-3); Check("origin falls too", 0, m[14], 287.5, 1e-3);
    Check("x axis points along y", 0, m[1], 2, 1e-4); Check("y axis points against x", 0, m[4], -2, 1e-4); Check("z axis stays", 0, m[10], 2, 1e-4); Check("last column stays", 0, m[3] + m[7] + m[11], 0, 0); Check("and the one", 0, m[15], 1, 0);
    { float a[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 6, 7, 1 }, o[3] = { 5, 6, 7 }; const float none[3] = {}; MoveOn(a, o, none, none, 0.03f); Check("at rest nothing moves", 0, std::fabs(a[0] - 1) + std::fabs(a[12] - 5) + std::fabs(a[13] - 6) + std::fabs(o[2] - 7), 0, 1e-5); }
    { float a[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 }, o[3] = {}; const float w[3] = { 3, -2, 5 }; for (int i = 0; i < 500; ++i) MoveOn(a, o, speed, w, 0.002f);
      float b[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 }, p[3] = {}; MoveOn(b, p, speed, w, 1); double off = 0; for (int i = 0; i < 15; ++i) off = std::max(off, (double)std::fabs(a[i] - b[i])); Check("small steps end where one long one does", 0, off, 0, 0.01); }
    printf("effects: %d checks, %d failures\n", checks, fails); return fails != 0;
}
