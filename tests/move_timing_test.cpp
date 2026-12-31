// Offline models of the stock decisions. Exercise the actual hooks with
// a local pawn, a script callback and a collision-free vertical sweep.
#include "../src/core/script.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <vector>

namespace ub {
void* engine;
template<> void*& Global<void*>(uintptr_t a) { assert(a == 0x1FF8B20); return engine; }
bool HookScript(const char*, ScriptHandler) { return false; }
ScriptHandler simulate;
void ScriptCall::original() {
    assert(!done);
    done = true;
    if (simulate) simulate(*this);
}
}
#include "../src/rate/move_timing.cpp"
using namespace move_timing;
namespace {
alignas(8) unsigned char game[0x300], lp[0x80], pc[0x400], pawn[0x900], world[0xD00], m[0x220], input[64];
void* players[] = {lp};
void Init() {
    ub::engine = game;
    At<int>(game, 0x2C0) = 1;
    At<void**>(game, 0x2BC) = players;
    At<void*>(lp, 0x40) = pc;
    At<void*>(pc, 0x1C0) = pawn;
    At<void*>(pawn, 0x9C) = world;
    At<void*>(m, 0x3C) = pawn;
}
void Start(float dt) {
    Pre(H);
    Pre(dt);
    At<float>(world, 0xC40) = dt;
}
void Action(ub::ScriptHandler hook, uint8_t action) {
    ub::Frame f{};
    f.locals = &action;
    ub::ScriptCall call{m, f, nullptr, false};
    hook(call);
    assert(call.done);
}
bool DropSaved(float dt, float target, bool fix) {
    Start(dt);
    At<uint8_t>(pawn, 0x68) = 2;
    At<float>(pawn, 0x728) = 1000;
    for (int n = 0; ; ++n) {
        Pre(dt);
        float drop = 996 + 1500 * (n * dt);
        float args[]{drop, dt};
        if (fix) CheckDrop(pawn, args);
        if (args[0] > 1000) return false;
        if (drop + 1500 * dt >= target) return true;
    }
}
void Falls(float dt) {
    for (float target : {1000.f, 1008.f, 1016.f, 1024.f, 1050.f}) {
        bool fixed = DropSaved(dt, target, true);
        bool stock = DropSaved(H, target, false);
        // A single 31 Hz sweep already spans two stock decisions.
        if (dt > H) assert(fixed == DropSaved(dt, target, false));
        else assert(fixed == stock);
    }
    Drop d;
    assert(!d.Hold(pawn, 1, 0, 1000, 1000, .002f));
    assert(d.Hold(pawn, 2, 0, 1003, 1000, .002f));
    assert(!d.Hold(pawn, 3, 4, 1006, 1000, .002f));
    assert(!d.Hold(pawn, 5, 4, 1010, 1000, .002f));
    assert(!d.Hold(pawn, 6, 4, 1200, 1000, .002f));
    Start(.002f);
    float args[] = {999, .002f};
    CheckDrop(pawn, args);
    Pre(.002f);
    At<unsigned>(pawn, 0x44) = 0x100;
    args[0] = 1002;
    CheckDrop(pawn, args);
    assert(args[0] == 1002);
    At<unsigned>(pawn, 0x44) = 0;
    // Crossing inside the update containing the boundary. The reference
    // starts its next interval just below the threshold.
    d = {};
    d.Hold(pawn, 1, 0, 975, 1000, .009f);
    d.Hold(pawn, 2, 0, 988.5f, 1000, .009f);
    assert(d.Hold(pawn, 3, 0, 1002, 1000, .009f));
}
int Count(float time, float dt) {
    int n = 0;
    while (time > 0) { time -= dt; ++n; }
    return n;
}
std::vector<float> stages;
size_t stage;
void __fastcall OriginalPost(void* obj, void*, float dt) {
    auto& value = At<float>(obj, 0x148);
    if (value > 0 && (value -= dt) <= 0) {
        value = 0;
        if (++stage < stages.size()) value = stages[stage];
    }
    At<float>(obj, 0x88) += dt;
}
int Timers(float dt, std::initializer_list<float> times, bool mixed = false) {
    Start(dt);
    stages = times;
    stage = 0;
    auto& value = At<float>(m, 0x148);
    auto& age = At<float>(m, 0x88);
    value = stages[0];
    age = 0;
    float expectedAge = 0;
    postMove = OriginalPost;
    int frames = 0, due = 0;
    double elapsed = 0;
    for (size_t i = 0; i < stages.size(); ++i) {
        due += Count(stages[i], H);
        assert(std::abs(Charged(stages[i]) - Count(stages[i], H) / 62.) < 1e-10);
        while (stage == i) {
            if (mixed) dt = frames % 2 ? .002f : .00675f;
            Pre(dt);
            float before = value;
            PostMove(m, nullptr, dt);
            elapsed += dt;
            expectedAge += dt;
            assert(age == expectedAge);
            if (dt == H && stage == i) assert(value == before - dt);
            ++frames;
            assert(frames < 10000);
        }
        assert(elapsed + 1e-7 >= due / 62. && elapsed - dt < due / 62. + 1e-7);
    }
    assert(value == 0);
    return frames;
}
void TestTimers(float dt) {
    int n = Timers(dt, {.28f, .30f, .45f});
    int before = Count(.28f, dt) + Count(.30f, dt) + Count(.45f, dt);
    std::printf("vault %d -> %d (%.3f ms), ", before, n, n*dt*1000.);
    Timers(dt, {.3f, .2f});
    Timers(dt, {.1f});
    Timers(dt, {.01f});
    Timers(dt, {.5f});
    Timers(dt, {.3f, .2f, .2f});
    Timers(dt, {.28f, .3f, .45f}, true);
    Start(dt);
    ub::Frame f{};
    f.node = updateVault = &f;
    f.object = m;
    for (float up : {0.f, .28f}) {
        float seek = up - dt;
        Seek(&f, &seek);
        assert(std::abs(seek - (up - H)) < 1e-7f);
    }
    f.node = nullptr;
    float unrelated = .278f;
    Seek(&f, &unrelated);
    assert(unrelated == .278f);
    // The move object can be reused. A replacement timer must not inherit
    // a deadline from a cancelled action or the previous activation.
    auto& value = At<float>(m, 0x148);
    auto& age = At<float>(m, 0x88);
    stage = 0;
    stages = {.5f};
    value = .5f;
    PostMove(m, nullptr, dt);
    value = .1f;
    age = 0;
    int n2 = 0;
    do {
        PostMove(m, nullptr, dt);
        ++n2;
        assert(n2 <= 460);
    } while (stage == 0);
    assert(n2 == int(std::ceil(7. / (62 * double(dt)) - 1e-5)));
    value = .5f;
    At<void*>(m, 0x3C) = nullptr;
    PostMove(m, nullptr, dt);
    assert(value == .5f - dt);
    At<void*>(m, 0x3C) = pawn;
}
bool pulled;
void ModelGrab(ub::ScriptCall& call) {
    requested.Set(m, call.local<uint8_t>(0) == 7);
}
bool Grab(float dt, double release, uint8_t next, bool fix) {
    Start(dt);
    At<uint8_t>(pawn, 0x4FE) = 3;
    foldedType = 0x192;
    At<uint8_t>(m, foldedType) = 1;
    requested = {0x194, 2};
    requested.Set(m, false);
    ub::simulate = ModelGrab;
    // The last stock action before a 160 ms animation end is at 145.16 ms.
    for (int n = 0; n * dt <= .160; ++n) {
        At<float>(m, 0x88) = n * dt;
        uint8_t a = n * dt < release ? 7 : next;
        if (fix) Action(GrabAction, a);
        else requested.Set(m, a == 7);
    }
    ub::simulate = [](ub::ScriptCall&) { pulled = requested.Get(m); };
    if (fix) Action(GrabEnd, 0);
    else pulled = requested.Get(m);
    return pulled;
}
bool forcedStop;
bool Tap(float dt, double release, bool fix) {
    Start(dt);
    At<uint8_t>(pawn, 0x4FE) = At<uint8_t>(pawn, 0x68) = 1;
    accelTime = 0x200;
    playerInput = 0x204;
    forward = 0;
    strafe = 4;
    At<void*>(pc, playerInput) = input;
    auto& t = At<float>(pc, accelTime);
    t = 0;
    for (int n = 0; n * dt < release; ++n) t += dt;
    ub::simulate = [](ub::ScriptCall& c) {
        auto& elapsed = c.field<float>(accelTime);
        forcedStop = elapsed > 0 && elapsed < .15f;
        elapsed = 0;
    };
    ub::Frame f{};
    f.locals = reinterpret_cast<uint8_t*>(&dt);
    ub::ScriptCall call{pc, f, nullptr, false};
    if (fix) Walk(call); else call.original();
    assert(t == 0);
    return forcedStop;
}
// Walk sees neither the dodge (PlayerGrabbing) nor the landing sweep.
// Feed completed moves to the next tick just as the controller sees them.
void SideLanding(float dt) {
    for (int variant = 0; variant < 10; ++variant) {
        Start(dt);
        auto& move = At<uint8_t>(pawn, 0x4FE);
        auto& physics = At<uint8_t>(pawn, 0x68);
        auto& yaw = At<int>(pc, 0xF8);
        auto& elapsed = At<float>(pc, accelTime);
        auto& f = At<float>(input, forward);
        auto& s = At<float>(input, strafe);
        auto poll = [&](int state, bool walk = true) {
            move = uint8_t(state);
            physics = move == 1 ? 1 : 2;
            Pre(dt);
            if (!walk) return;
            ub::Frame frame{};
            frame.locals = reinterpret_cast<uint8_t*>(&dt);
            ub::ScriptCall c{pc, frame, nullptr, false};
            Walk(c);
            assert(c.done);
        };
        ub::simulate = [](ub::ScriptCall& c) {
            forcedStop = false;
            if (At<uint8_t>(pawn, 0x68) != 1) return;
            auto& t = c.field<float>(accelTime);
            if (At<float>(input, forward) || At<float>(input, strafe)) t += c.local<float>(0);
            else { forcedStop = t > 0 && t < .15f; t = 0; }
        };
        elapsed = 0;
        yaw = 0;
        f = 1; s = 0;
        poll(variant == 1 ? 2 : 33, false);
        poll(2);
        yaw = -16384;
        for (int i = 0; i*dt < .07; ++i) poll(1);
        // A running jump lasts about .793 s. At stock rate the first
        // grounded poll already sees strafe. Short steps see neutral.
        int n = 1;
        for (; n*dt < .793; ++n) {
            if (n*dt > .64) yaw = variant == 2 ? -16384 : 0;
            if (n*dt > .66) f = 0;
            if (variant == 3 && n*dt > .3 && n*dt < .4) s = 1; else s = 0;
            if (variant == 4 && n == 3) Pre(H);
            if (variant == 5 && n == 4) At<unsigned>(pawn, 0x44) = 0x100;
            if (variant == 8 && n == 4) f = 0;
            if (variant == 8 && n == 5) f = 1;
            poll(n*dt < .64 ? 11 : 2, variant != 9 || n != 5);
            At<unsigned>(pawn, 0x44) = 0;
        }
        for (; n*dt < .830; ++n) {
            if (variant != 6 && (n*dt >= .8 || variant == 7)) s = -1;
            poll(1);
            bool extra = dt < H && n*dt < 50./62;
            if (variant == 0 || variant == 7 || (variant == 6 && extra)) assert(!forcedStop);
            else if (!s) { assert(forcedStop); break; }
        }
        f = s = 0;
        ub::simulate = nullptr;
    }
}
void Inputs(float dt) {
    for (double t : {.120, .154}) assert(Grab(dt, t, 0, true) == Grab(H, t, 0, false));
    if (dt < H) assert(!Grab(dt, .150, 8, true));
    for (double t : {.12, .148, .170}) assert(Tap(dt, t, true) == Tap(H, t, false));
    if (dt <= H) assert(Tap(dt, .14, true) == Tap(H, .14, false));
    assert(!LongTap(9 * H, dt) && !LongTap(.2f, dt));
    fold.Input(m, 0, 7);
    assert(!fold.Recent(m, H) && !fold.Recent(input, .002f));
    ub::simulate = nullptr;
    Action(GrabStop, 0);
    assert(!fold.Recent(m, .002f));
}

struct Ring {
    float times[40], distances[40]{};
    Speeds s{0, 3, .075f, 0, 40, 0, 0, times, 40, 40, distances, 40, 40};
    Ring() { for (auto& t : times) t = .075f; }
    void Original(float v, float dt) {
        s.elapsed += dt;
        s.distance += v * dt;
        if (s.elapsed > s.interval) {
            distances[s.index] = s.distance;
            times[s.index] = s.elapsed;
            s.elapsed = s.distance = 0;
            s.index = (s.index+1)%40;
        }
    }
    float Query() const {
        float t = 0, d = 0;
        for (int i = 0; i < 3; ++i) {
            int slot = (s.index + 40 - i)%40;
            t += times[slot]; d += distances[slot];
        }
        return d/t;
    }
};
void HistoryTest(float dt) {
    Start(dt);
    Ring original, reference, fixed;
    At<unsigned>(pawn, 0x41C) = 8;
    At<float>(pawn, 0x100) = 600;
    At<float>(pawn, 0x104) = 0;
    auto& s = At<Speeds>(pawn, 0x570);
    s = fixed.s;
    int ticks = 0;
    for (int i = 1; i <= int(6.5/dt); ++i) {
        // Reverse direction for the fifth second. Time still accumulates.
        bool count = i <= std::lround(4/dt) || i > std::lround(5/dt);
        At<unsigned>(pawn, 0x41C) = count ? 8 : 0;
        original.Original(count ? 600.f : 0.f, dt);
        while ((ticks+1)/62. <= double(i)*dt + 1e-6) {
            reference.Original(ticks < 248 || ticks >= 310 ? 600.f : 0.f, H);
            ++ticks;
        }
        if (!Sample(pawn, &dt)) {
            assert(dt == H);
            fixed.Original(count ? 600.f : 0.f, dt);
        } else fixed.s = s;
        assert(fixed.s.index == reference.s.index);
        assert(std::abs(fixed.Query() - reference.Query()) < .001f);
        if (i == int(3.1/dt)) {
            assert(fixed.s.index == 38);
            std::printf("speed %.3f -> %.3f, ", original.Query(), fixed.Query());
        }
    }
    // Split an update crossing a bin, then a hitch crossing several.
    Ring varied;
    History h;
    h.Add(varied.s, 200, .07f);
    h.Add(varied.s, 600, .02f);
    assert(varied.s.index == 1);
    assert(std::abs(varied.distances[0] - (14 + (5./62 - .07)*600)) < .001);
    h.Add(varied.s, 0, .24f);
    assert(varied.s.index == 4 && std::abs(varied.distances[1] - (.09 - 5./62)*600) < .001);
    assert(varied.distances[2] == 0 && varied.distances[3] == 0);
}
int __fastcall Clear(void*, void*, void* p, float* delta, void*, unsigned, void* hit) {
    At<float>(p, 0xF0) += delta[2];
    At<float>(hit, 0x20) = 1;
    return 1;
}
double Barge(float dt, bool fix, bool ceiling = false) {
    Start(dt);
    At<uint8_t>(pawn, 0x4FE) = 85;
    At<float>(m, 0x1EC) = .25f;
    At<float>(m, 0x1F0) = 60;
    auto& z = At<float>(pawn, 0xF0);
    z = 32768;
    boostInstalled = true;
    sweep = Clear;
    float left = 60;
    double total = 0;
    for (int n = 0; left > 0; ++n) {
        float args[] = {240 * dt, left, dt};
        if (fix) BoundBoost(m, args);
        left = args[1] - args[0];
        assert(n < 3000);
        if (ceiling) continue;
        float d[] = {0, 0, args[0]}, hit[16]{};
        total += args[0];
        BoostSweep(nullptr, nullptr, pawn, d, nullptr, 0, hit);
    }
    if (fix && dt != H) assert(std::abs(z - 32768. - total) < .004);
    return total;
}
int rungNumber, stops;
uintptr_t ladderTable[256]{}, pawnTable[300]{};
uintptr_t* ladder = ladderTable;
int __fastcall ClosestMock(void*, void*, float) { return rungNumber; }
void __fastcall StopMock(void*, void*, int type, float) { assert(type == 2); ++stops; }
bool Climb(float dt, double maxAt, int number, bool fix) {
    Start(dt);
    closestStep = ClosestMock;
    stopAnim = StopMock;
    ladderTable[0x34C/4] = uintptr_t(closestStep);
    pawnTable[0x468/4] = uintptr_t(stopAnim);
    At<uintptr_t*>(pawn, 0) = pawnTable;
    At<uint8_t>(pawn, 0x4FE) = 21;
    At<float>(pawn, 0x108) = 0;
    auto& flags = At<unsigned>(pawn, 0x41C);
    flags = 0;
    animName = 0xA0;
    animNode = 0xB0;
    playing = {0x194, 1};
    precise = {0x4C, 4};
    playing.Set(m, false); precise.Set(m, false);
    At<void*>(m, 0x198) = &ladder;
    rungNumber = number; stops = 0;
    ub::simulate = [](ub::ScriptCall& c) {
        if (playing.Get(m) || precise.Get(m)) return;
        if ((At<unsigned>(pawn, 0x41C) & 0x80) && rungNumber > 4) At<unsigned>(pawn, 0x41C) |= 0x20;
        else if (c.local<uint8_t>(0)) {
            playing.Set(m, true); precise.Set(m, true);
            At<float>(m, 0x148) = .1f;
            At<void*>(m, animNode) = input;
            At<float>(pawn, 0x108) = -96;
        }
    };
    for (int i = 0; ; ++i) {
        float t = i*dt;
        bool maxDown = t >= maxAt;
        uint8_t a = maxDown ? 10 : t >= .004 ? 8 : 0;
        if (maxDown) flags |= 0x80;
        At<uint8_t>(pawn, 0x505) = maxDown ? 4 : 0;
        At<float>(m, 0x88) = t;
        if (fix) Action(ClimbAction, a);
        else {
            ub::Frame f{};
            f.locals = &a;
            ub::ScriptCall c{m, f, nullptr, false};
            c.original();
        }
        if (maxDown) break;
    }
    if (stops) {
        assert(stops == 1 && !playing.Get(m) && !precise.Get(m));
        assert(At<float>(m, 0x148) == 0 && At<float>(pawn, 0x108) == 0);
    }
    return (flags & 0x20) != 0;
}
void TestRate(int rate) {
    float dt = 1.f / rate;
    std::printf("%d Hz, ", rate);
    Falls(dt);
    TestTimers(dt);
    Inputs(dt);
    SideLanding(dt);
    HistoryTest(dt);
    auto base = Barge(dt, false), fixed = Barge(dt, true);
    assert(std::abs(fixed - Barge(H, false)) < .001);
    assert(Barge(dt, true, true) == 0);
    std::printf("barge %.4f -> %.4f, ", base, fixed);
    for (int number : {4, 8}) {
        for (double maxAt : {.004, .010})
            assert(Climb(dt, maxAt, number, true) == Climb(H, maxAt, number, false));
    }
    if (dt < H) assert(!Climb(dt, .030, 8, true));
    Rung r{m, &ladder, input, 0};
    assert(!r.Matches(m, &ladder, input, H));
    assert(!r.Matches(m, nullptr, input, .001f));
    assert(!r.Matches(m, &ladder, nullptr, .001f));
    std::printf("save / pull / stop / fast");
    for (bool fix : {false, true}) {
        bool save = DropSaved(dt, 1008, fix);
        bool pull = Grab(dt, .154, 0, fix);
        bool stop = Tap(dt, .148, fix);
        bool fast = Climb(dt, .010, 8, fix);
        std::printf(" %s%d%d%d%d", fix ? "-> " : "", save, pull, stop, fast);
    }
    std::puts("");
}

// Recreate the four stack layouts and return directly from each trampoline.
// The synthetic call pushes four bytes where the game uses a jump.
__declspec(naked) void Resume() { __asm ret }
void Sites() {
    Start(.002f);
    compareDrop = position = sample = debitBoost = (void*)Resume;
    sampleDone = uintptr_t(Resume);
    At<uint8_t>(pawn, 0x68) = 2;
    At<uint8_t>(pawn, 0x4FE) = 85;
    At<float>(pawn, 0x728) = 1000;
    fall.Hold(pawn, frame-1, 0, 999, 1000, .002f);
    Ring ring;
    auto& s = At<Speeds>(pawn, 0x570);
    s = ring.s;
    ub::Frame f{};
    f.node = updateVault = &f;
    f.object = m;
    At<float>(m, 0x1EC) = .25f;
    At<float>(m, 0x1F0) = 60;
    boostInstalled = true;
    float drop = 1002, seek = .278f, delta = .48f, left = .1f;
    __asm {
        sub esp, 0C0h
        mov ecx, step
        mov [esp + 18h], ecx
        mov [esp + 0BCh], ecx
        lea eax, pawn
        movss xmm0, drop
        call DropSite
        movss drop, xmm0
        lea esi, pawn
        call SampleSite
        lea esi, f
        movss xmm0, seek
        movss [esp + 4], xmm0
        call PositionSite
        movss xmm0, [esp + 4]
        movss seek, xmm0
        lea esi, m
        movss xmm1, delta
        movss xmm2, left
        call BoostSite
        movss delta, xmm1
        movss left, xmm2
        add esp, 0C0h
    }
    assert(drop == 1000 && s.elapsed == step);
    assert(std::abs(seek - (.28f - H)) < 1e-7);
    assert(std::abs(delta - .1f * (16 * H / .25f)) < 1e-6 && left == delta);
}
} // namespace
int main() {
    Init();
    assert(Count(.5f, H) == 32 && Count(.1f, H) == 7);
    for (int rate : {31, 62, 144, 500, 1000, 4000}) TestRate(rate);
    Sites();
    Pre(H);
    assert(!Variable(.002f));
    Pre(.002f);
    assert(!Variable(H));
    ub::Shared().inStep = true;
    assert(!Variable(.002f));
    puts("move timing passed");
}
