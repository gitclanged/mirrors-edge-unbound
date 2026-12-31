// Standalone tests of the same time gate and transition hooks as the DLL.
#include "../src/core/script.h"
namespace ub {
char* testEngine;
template<> char*& Global<char*>(uintptr_t) { return testEngine; }
}
#include "../src/rate/stock_windows.cpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <utility>

namespace ub {
bool IsA(const void*, const void*) { return false; }
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool HookScript(const char*, ScriptHandler) { return false; }
void (*simulate)(ScriptCall&);
void ScriptCall::original() {
    assert(!done);
    done = true;
    if (simulate) simulate(*this);
}
}

using namespace stock_windows;
alignas(8) unsigned char player[0x600], other[0x600];
static void Timing() {
    // Sweep the location of the animation end inside the step. Measure the
    // gate separately from the game's own guaranteed first Walking poll.
    for (int rate : {30, 62, 144, 500, 1000, 4096}) {
        float dt = 1.f / rate;
        int samples = 0, extended = 0;
        for (int i = 0; i < 1024; ++i) {
            double elapsed = (i+.5)*dt/1024;
            Window w{player, elapsed-dt, {}, false};
            for (int j = 0; j < 100; ++j) {
                w.Advance(dt);
                bool ok = w.Allows(player, 1, Fall, Fall);
                bool inside = rate != 62 && elapsed < ub::kStockDt;
                assert(ok == (j > 0 && inside));
                samples += w.pawn != nullptr;
                extended += ok;
                w.fell = true;
                elapsed += dt;
            }
        }
        double mean = samples * double(dt) / 1024;
        if (rate == 62) assert(!samples);
        else assert(std::abs(mean - ub::kStockDt) <= dt / 1024);
        double total = dt + extended * double(dt) / 1024;
        assert(std::abs(total - (rate < 62 ? dt : ub::kStockDt)) <= dt / 1024);
        std::printf("%d Hz, mean including native poll %.5f ms\n", rate, total*1000);
    }
    Window w{player, 0, {}, true};
    assert(w.Allows(player, 1, Fall, Fall));
    assert(w.Allows(player, 5, Fall, Fall));
    assert(!w.Allows(other, 1, Fall, Fall));
    assert(!w.Allows(player, 3, Fall, Fall));
    assert(!w.Allows(player, 1, Walk, Fall));
    assert(!w.Allows(player, 1, Fall, Walk));
    w.age = ub::kStockDt;
    assert(!w.Allows(player, 1, Fall, Fall));
    for (float bad : {0.f, -1.f, reference, .04f, std::numeric_limits<float>::quiet_NaN()}) {
        Window s{player, 0, {}, true};
        s.Advance(bad);
        assert(!s.pawn);
    }
    double t = .00041;
    Window mixed{player, t, {}, true};
    for (float dt : {.0027f, .0008f, .006f, .001f, .0012f, .003f, .004f, .001f}) {
        mixed.Advance(dt);
        t += dt;
        assert(mixed.Allows(player, 1, Fall, Fall) == (t < ub::kStockDt));
    }
}
static void ClipTimes() {
    // Use the actual left and right durations. Include the native Walking
    // poll, the tap on an animation crossing, and the later Falling polls.
    for (double length : {25./30, 23./30}) {
        double centre = length == 25./30 ? 52./62 : 48./62;
        double start = length - Lead(length, reference);
        assert(std::abs(start - (centre - ub::kStockDt/2)) < 1e-10);
        for (int hz : {30, 62, 144, 500, 1000}) {
            double period = 1./hz;
            int native = int(std::ceil(length / period - 1.e-8));
            double excess = native * period - length;
            double age = excess - period + Lead(length, period);
            bool extra = period < ub::kStockDt && age >= 0;
            Window w{player, age};
            w.Advance(float(period));
            int count = 1 + int(extra);
            w.fell = true;
            while (w.pawn) {
                w.Advance(float(period));
                count += w.Allows(player, PressJump, Fall, Fall);
            }
            if (hz <= 62) assert(count == 1);
            if (hz == 500) assert(count == 8);
            if (hz == 1000) assert(count == 16);
            double mid = (native - int(extra) + .5*(count-1)) * period;
            double ideal = length - Lead(length, period) + ub::kStockDt/2;
            assert(std::abs(mid - ideal) <= period*.5 + 1.e-8);
        }
    }
    pressedOn = player;
    window = {};
    Post(.002f);
    assert(!pressedOn);
}
static void SwitchExit() {
    alignas(8) char engine[0x300]{}, local[0x50]{}, pc[0x200]{}, world[0xD00]{}, node[0x130]{}, clip[0x60]{};
    void* people[] = {local};
    ub::testEngine = engine;
    At<int>(engine, 0x2C0) = 1;
    At<void**>(engine, 0x2BC) = people;
    At<void*>(local, 0x40) = pc;
    At<void*>(pc, 0x1C0) = player;
    At<void*>(player, 0x9C) = world;
    At<void*>(node, 0x118) = clip;
    At<float>(node, 0xC4) = At<float>(clip, 0x58) = 1;
    At<float>(clip, 0x50) = .8f;
    installed = true;
    ub::simulate = [](ub::ScriptCall& c) { c.field<uint8_t>(0x68) = c.field<uint8_t>(0x4FE) = Walk; };
    for (int hz : {62,144,500,1000}) {
        float dt = 1.f/hz;
        for (bool reach : {false, true}) {
            window = {};
            Pre(dt);
            reaching = reach ? player : nullptr;
            At<float>(world, 0xC40) = dt;
            At<uint8_t>(player, 0x4FE) = Disarm;
            At<uint8_t>(player, 0x68) = Flying;
            uint8_t args[12]{};
            At<void*>(args, 0) = node;
            // Measured excess of the 800 ms missed disarm animation.
            At<float>(args, 8) = hz == 144 ? .0055546f : dt - .0000032f;
            ub::Frame frame{};
            frame.locals = args;
            ub::ScriptCall c{player, frame, nullptr, false};
            Remember(player, PressJump);
            AnimEnd(c);
            assert(c.done);
            // Finish consumes the rejected press before looking up the
            // move manager. The next Walking poll always belongs to UE.
            int count = 1 + int(!pressedOn);
            Post(dt);
            window.fell = true;
            for (int i = 0; i < 25; ++i) {
                Pre(dt);
                Post(dt);
                Pre(dt);
                bool jump = window.Allows(player, PressJump, Fall, Fall);
                bool crouch = window.Allows(player, PressCrouch, Fall, Fall);
                if (!reach) assert(jump == crouch);
                if (reach && hz == 144 && !i) assert(crouch && !jump);
                count += jump;
            }
            if (reach) {
                assert(count == hz/62);
                std::printf("switch %d Hz, %d polls, %.5f ms\n", hz, count, count*1000./hz);
            }
        }
    }
    ub::testEngine = nullptr;
    reaching = nullptr;
    installed = false;
    At<void*>(player, 0x9C) = nullptr;
    ub::simulate = nullptr;
}
static void ReactionTime() {
    for (float scale : {1.f,.8f,.5f,.4f,.2f,.1f}) {
        for (int hz : {30,62,144,500,1000}) {
            const float real = 1.f / hz, world = real * scale;
            Pre(real);
            assert(StockStep() == (hz == 62));
            for (int i = 0; i <= 32; ++i) {
                float excess = world * (i / 32.f);
                for (double clip : {0., 25./30, 23./30}) {
                    double age = InitialAge(world, real, excess, clip);
                    double expected = (i/32. - 1.) * real + Lead(clip / scale, real);
                    assert(std::abs(age - expected) < .000002);
                }
            }
            Window w{player, InitialAge(world, real, 0, 0), {}, true};
            w.Advance(real);
            double elapsed = 0;
            for (int i = 0; i < 40; ++i) {
                assert(w.Allows(player, PressJump, Fall, Fall) ==
                    (hz != 62 && elapsed < ub::kStockDt * scale));
                elapsed += world;
                w.Advance(real);
            }
        }
    }
    window = {player,.002,{},true};
    Pre(reference);
    assert(!window.pawn);
#if __has_include("../src/rate/engine62.h")
    ub::Shared().inStep = true;
    Pre(.002f);
    assert(StockStep());
    ub::Shared().inStep = false;
    assert(!StockStep());
#endif
}
static void LaunchTimes() {
    SideJump turn{player, 0, {680,-6}};
    assert(turn.Carried({682,-9}));
    assert(!turn.Carried({4,-6}) && !turn.Carried({-680,6}));
    // Same contact in the sweep, at different subdivisions. Account for
    // the engine's trace pullback when deriving the walking remainder.
    constexpr double H = ub::kStockDt, speed = 680, contact = .3858;
    double target = std::ceil(contact/H)*H - (contact - 1/speed);
    for (int hz : {144, 240, 360, 500, 1000, 4096}) {
        double dt = 1./hz, impact = contact - .1*dt;
        double start = std::floor(impact/dt)*dt;
        double walk = start + dt - impact;
        assert(std::abs(Remaining(start, dt, walk, speed) - target) < 1e-8);
        for (int angle : {-5461,5461}) {
            int yaw = int(std::round(angle*std::pow(1-H/.2,dt/H)));
            const int into = angle > 0 ? 1 : -1;
            int answer = LaunchYaw(yaw, 0, into, dt, .2);
            assert(std::abs(answer - angle*(1-H/.2)) < 1.1);
            assert(LaunchYaw(yaw, 0, -into, dt, .2) == yaw);          // looking away from the wall: the game leaves the view alone
        }
    }
    assert(LaunchYaw(12345, 0, 1, H, .2) == 12345);
    assert(LaunchYaw(12345, 0, 1, .002, 0) == 12345);
    assert(LaunchYaw(32760, 0, 1, .002, .2) == 32760);
    assert(LaunchYaw(65530, 4000, -1, .002, .2) > 0);
    assert(LandingTime(other, .006, .002) == .006);
}
static Speed expected;
static uint8_t choice;
static bool reject, slideWalked;
static void __fastcall SetTestPhysics(void* p, void*, int mode, void* base, float x, float y, float z) {
    assert(p == player && mode == Walk && !base && x == 0 && y == 0 && z == 1);
    assert(ub::At<uint8_t>(p, 0x4FE) == Slide);
    assert(ub::At<float>(p, 0x108) == -935);
    ub::At<uint8_t>(p, 0x68) = Walk;
    slideWalked = true;
}
static void Decide(ub::ScriptCall& c) {
    auto speed = c.field<Speed>(0x100);
    assert(speed.x == expected.x && speed.y == expected.y);
    assert(c.field<uint8_t>(0x68) == Fall);
    if (c.field<uint8_t>(0x4FE) == Walk) {
        if (!choice) return;
        ub::Frame f{};
        f.locals = &choice;
        ub::ScriptCall change{player, f, nullptr, false};
        SetMove(change);
        assert(change.done);
    } else {
        assert(c.field<uint8_t>(0x4FE) == Fall && c.local<uint8_t>(0) == choice);
        if (!reject) c.field<uint8_t>(0x4FE) = choice;
    }
}
static void Transitions() {
    assert(Candidate(WallKick, Fall) && Candidate(91, Fall) && Candidate(25, Fall) && Candidate(35, Fall));
    assert(Candidate(Disarm, Flying));
    assert(!Candidate(91, Walk) && !Candidate(WallKick, Walk) && !Candidate(Walk, Fall));
    assert(!Candidate(Jump, Flying));
    Speed kick{-125,896};
    ub::Frame f{};
    uint8_t next = Fall;
    f.locals = &next;
    auto& state = ub::At<uint8_t>(player, 0x4FE);
    auto& physics = ub::At<uint8_t>(player, 0x68);
    auto& v = ub::At<Speed>(player, 0x100);
    state = Walk;
    physics = Fall;
    window = {player, .001, kick};
    ub::ScriptCall call{player, f, nullptr, false};
    SetMove(call);
    assert(window.fell && call.done);
    ub::ScriptCall bot{other, f, nullptr, false};
    Landed(bot);
    assert(window.pawn == player && bot.done);
    call.done = false;
    Landed(call);
    assert(!window.pawn && call.done);
    Remember(player, PressCrouch);
    Remember(player, PressJump);
    assert(pressedOn == player && pressed == PressCrouch);
    Post(.002f);
    assert(!pressedOn);
    setPhysics = SetTestPhysics;
    ub::simulate = Decide;
    for (Speed launch : {kick, Speed{600,0}, Speed{700,0}, Speed{-300,0}, Speed{0,0}}) {
        for (Speed coast : {Speed{-103,713}, Speed{590,0}, Speed{0,0}, Speed{421,353}}) {
            for (uint8_t target : {uint8_t(0), Jump, Dodge, Slide, Disarm, uint8_t(7)}) {
                for (bool refuse : {false,true}) {
                    choice = target;
                    reject = refuse;
                    slideWalked = false;
                    expected = launch;
                    state = physics = Fall;
                    v = coast;
                    call.done = false;
                    ub::At<float>(player, 0x108) = -8;
                    window = {player, .003, launch, true, launch.x > 0 || launch.y != 0, -935};
                    Choose(call, player);
                    bool accepted = target && !refuse;
                    auto want = accepted ? launch : coast;
                    assert(call.done && !selecting && state == (accepted ? target : Fall));
                    assert(v.x == want.x && v.y == want.y);
                    assert(slideWalked == (accepted && target == Slide));
                    assert(physics == (slideWalked ? Walk : Fall));
                    assert(ub::At<float>(player, 0x108) == (slideWalked ? -935 : -8));
                    assert(target ? !window.pawn : window.pawn == player);
                }
            }
        }
    }
    ub::simulate = nullptr;
    setPhysics = nullptr;
}
static void EraseOutputs(ub::ScriptCall& c) {
    assert(c.self == player);
    auto e = c.local<void*>(4);
    auto links = ub::At<Output*>(e,0x94);
    for (int i=0; i<3; ++i) links[i].flags &= ~1u;
    --ub::At<int>(e,0xD0);
}
static void RepeatedUse() {
    // Two independent physical releases must fit the same stock interval.
    for (int hz : {144, 240, 500, 1000, 4096}) {
        for (int k = 1; k < hz / 40; ++k) {
            int success = 0;
            for (int i=0; i<256; ++i) {
                double phase = (i+.5)*ub::kStockDt/256;
                Use u{other,other,player,15};
                for (int j=0; j<k; ++j) u.Advance(1./hz, phase);
                if (u.Matches(player,other,other,15)) ++success;
                assert(!u.Matches(other,other,other,15) && !u.Matches(player,player,other,15));
                assert(!u.Matches(player,other,player,15) && !u.Matches(player,other,other,61));
            }
            assert(std::abs(success/256. - std::max(0.,1.-62.*k/hz)) < .004);
        }
    }
    ub::simulate = EraseOutputs;
    Output links[3]{};
    ub::At<Output*>(other,0x94) = links;
    ub::At<int>(other,0x98) = 3;
    void* args[]{other,other};
    ub::Frame frame{};
    frame.locals = (uint8_t*)args;
    auto press = [&] {
        ub::At<int>(other,0xD0) = 1;
        links[0].flags = 1; links[1].flags = 2; links[2].flags = 9;
        ub::ScriptCall c{player,frame,nullptr,false};
        RejectUse(c,other,other,ub::At<uint8_t>(player,0x4FE));
        assert(c.done && ub::At<int>(other,0xD0) == 0 && links[1].flags == 2);
        assert(links[2].flags == (8u | links[0].flags));
        return links[0].flags;
    };
    for (int m=0; m<100; ++m) {
        assert(InUseMove(uint8_t(m)) == (m == 15 || m == 16 || m == 61));
        if (!InUseMove(uint8_t(m))) continue;
        ub::At<uint8_t>(player,0x4FE) = uint8_t(m);
        used = {};
        double phase = 0;
        assert(!press());
        used.Advance(.004, phase);
        assert(press());
        assert(!press());
        used.Advance(.013, phase);
        assert(!press());
        used.Advance(.003, phase);
        ub::At<int>(other,0xec) = 1;
        assert(!press());
        ub::At<int>(other,0xec) = 0;
        assert(!press());
        used.Advance(.02, phase);
        assert(!used.event);
    }
    ub::simulate = nullptr;
}
// Presses as (start, end) in ms before a landing. The original looks at the key once per 62 Hz tick; compare its verdict over all phases with ours,
// which also has the immediate look of the short tick.
static double Rolls(double hz, std::initializer_list<std::pair<double, double>> presses, bool ours) {
    const double dt = hz == 62 ? ub::kStockDt : 1/hz; int made = 0; const int phases = 97;
    for (int k = 0; k < phases; ++k) {
        RollPress seen; bool held = false; double at = -10, t = -1.5 - dt*k/phases;
        for (;; t += dt) {
            bool down = false; for (auto& p : presses) down |= t*1000 >= -p.first && t*1000 < -p.second;
            if (!down) held = false; else if (!held) { held = true; if (at + .6 < t) at = t; }
            if (t + dt > 0) break;                                      // the landing is inside this tick, whose look at the key was just now
            if (ours) seen.Poll(player, down, float(t + 100), dt);
        }
        made += at + .2 > t || (ours && seen.Fresh(float(t + 100)));
    }
    return double(made)/phases;
}
static void RollPresses() {
    for (double hz : {144., 500., 1000., 3000.}) {
        for (double early = 10; early < 400; early += 5) {
            const double stock = Rolls(62, {{early, -50}}, false), now = Rolls(hz, {{early, -50}}, true);
            if (early < 200) assert(now == 1);                          // every press the original can count
            if (early > 211 + 2000/hz) assert(now == 0);                // and not much earlier ones
            assert(stock <= 1);
        }
        const double step = 1000/hz;
        for (double brush : {4., 8., 14.}) if (brush > step) {          // brushed 400 ms before, pulled at 120: at 62 Hz luck, here always
            assert(Rolls(hz, {{400, 400 - brush}, {120, -50}}, true) == 1);
            assert(Rolls(hz, {{400, 400 - brush}, {120, -50}}, false) == 0);
            if (brush + step < 20) assert(Rolls(hz, {{400, 400 - brush}, {380, 380 - brush}, {350, 350 - brush}, {120, -50}}, true) == 1);
        }
        assert(Rolls(hz, {{300, 234}, {100, -50}}, true) == 0 && Rolls(62, {{300, 234}, {100, -50}}, false) == 0);     // mashing does not help
        assert(Rolls(hz, {{500, -50}}, true) == 0);                     // nor does holding it all the way
    }
}
static void RollInTheLandingTick() {                          // brushed, then pulled in the very tick of the landing: the look comes before the end of the tick
    int who; RollPress r; float t = 100;
    auto tick = [&](bool key) { r.Poll(&who, key, t, .002); t += .002f; };
    for (int i = 0; i < 5; ++i) tick(false);
    tick(true); tick(true); for (int i = 0; i < 125; ++i) tick(false);
    assert(!r.Fresh(t)); r.Poll(&who, true, t, 0); assert(r.Fresh(t));
    tick(true); for (int i = 0; i < 9; ++i) tick(true); tick(false); assert(r.Fresh(t));      // and it stays a whole press
}
int main() {
    SwitchExit();
    RollPresses();
    RollInTheLandingTick();
    RepeatedUse();
    Timing();
    ClipTimes();
    ReactionTime();
    LaunchTimes();
    Transitions();
    std::puts("stock_windows_test passed");
}
