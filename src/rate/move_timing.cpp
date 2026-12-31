// The player gets a real update every frame. Only these decisions used to
// count whole updates at the original rate.
#include "../core/script.h"
#include <cmath>

namespace move_timing {
using ub::At;
constexpr float H = float(ub::kStockDt);
float step;
unsigned frame;

void* Controller() {
    auto e = ub::Global<void*>(0x1FF8B20);
    if (!e || At<int>(e, 0x2C0) < 1) return nullptr;
    auto players = At<void**>(e, 0x2BC);
    return players && players[0] ? At<void*>(players[0], 0x40) : nullptr;
}
bool Local(void* pawn) {
    auto pc = Controller();
    return pawn && pc && pawn == At<void*>(pc, 0x1C0);
}
bool Variable(float dt) {
    return step > 0 && step != H && dt > 0 && dt != H && std::isfinite(dt) && !ub::Shared().inStep;
}

// The stock sweep can reach the floor after crossing the death height.
// At a boundary between samples use just the part of the last displacement
// up to that boundary. Never change the height read by landing or damage.
struct Drop {
    void* pawn{};
    unsigned next{};
    float origin{}, previous{}, lastDt{};
    double phase{}, start{};

    bool Hold(void* p, unsigned tick, float from, float drop, float limit, float dt) {
        if (pawn != p || tick != next || origin != from || std::abs(drop - previous) > 128) {
            phase = 0;
            start = drop;
        } else {
            phase += lastDt;
            if (phase >= H) {
                phase -= H;
                start = drop - (drop - previous) * (phase / lastDt);
            }
        }
        pawn = p;
        next = tick + 1;
        origin = from;
        previous = drop;
        lastDt = dt;
        // A real sweep cannot be split. Use the closer of its two ends
        // so the allowance cannot run a whole extra frame past the boundary.
        return drop > limit && start <= limit && phase + .5 * dt < H;
    }
} fall;

void __fastcall CheckDrop(void* pawn, float* args) {
    float dt = args[1];
    if (!Variable(dt) || dt >= H || !Local(pawn) || At<uint8_t>(pawn, 0x68) != 2) return;
    if (At<unsigned>(pawn, 0x44) & 0x100) fall = {}; // no sweep across a teleport
    float limit = At<float>(pawn, 0x728);
    if (fall.Hold(pawn, frame, At<float>(pawn, 0x72C), args[0], limit, dt)) args[0] = limit;
}
void* compareDrop;
// 1206F0A, only the automatic transition to 72. EAX is the pawn,
// XMM0 the drop. The trampoline runs the original strict comparison.
__declspec(naked) void DropSite() {
    __asm {
        mov ecx, eax
        push eax
        push [esp + 20h]
        sub esp, 4
        movss [esp], xmm0
        mov edx, esp
        call CheckDrop
        movss xmm0, [esp]
        add esp, 8
        pop eax
        jmp [compareDrop]
    }
}

// At exactly half a second repeated float subtractions leave a positive
// remainder after 31 ticks. A ceil of the configured time would miss it.
double Charged(float time) {
    if (!(time > 0 && time <= 60)) return time;
    int n = 0;
    do { time -= H; ++n; } while (time > 0);
    return n * ub::kStockDt;
}
struct Timer {
    void* move{};
    float expected{}, age{};
    double left{};

    void Prepare(void* m, float& value, float active, float dt) {
        if (m != move || value != expected || active != age) left = Charged(value);
        move = m;
        left -= dt;
        // The native code still clears the timer, calls script and then
        // advances MoveActiveTime by the real dt even on a move change.
        value = left <= 1e-7 ? dt : float(left + dt);
        expected = value - dt;
    }
    void Finish(float value, float active) {
        age = active;
        if (!(value > 0)) { *this = {}; return; }
        if (expected <= 0) {
            // Only a new timer on this same object inherits overshoot.
            left += Charged(value);
            expected = value;
        }
    }
} timer;

using Tick = void(__fastcall*)(void*, void*, float);
Tick postMove;
void __fastcall PostMove(void* m, void* edx, float dt) {
    float& value = At<float>(m, 0x148);
    float& age = At<float>(m, 0x88);
    if (!Variable(dt) || !(value > 0) || !Local(At<void*>(m, 0x3C))) {
        if (m == timer.move) timer = {};
        return postMove(m, edx, dt);
    }
    timer.Prepare(m, value, age, dt);
    postMove(m, edx, dt);
    timer.Finish(value, age);
}

// Correct just the argument to the vault's one SetPosition call. Changing
// WorldInfo.DeltaSeconds would also affect traces, scripts and animation.
void* updateVault;
void __fastcall Seek(ub::Frame* f, float* time) {
    if (f->node != updateVault || !f->object) return;
    auto pawn = At<void*>(f->object, 0x3C);
    if (!Local(pawn)) return;
    auto world = At<void*>(pawn, 0x9C);
    float dt = world ? At<float>(world, 0xC40) : 0;
    if (Variable(dt)) *time = (*time + dt) - H;
}
void* position;
// AD1001, after the VM evaluated both arguments. ESI still holds FFrame.
__declspec(naked) void PositionSite() {
    __asm {
        mov ecx, esi
        lea edx, [esp + 8]
        call Seek
        jmp [position]
    }
}

struct Flag {
    int offset{};
    unsigned mask{};
    bool Find(const char* path) {
        auto property = ub::FindObject("BoolProperty", path);
        if (!property) return false;
        offset = At<int>(property, 0x64);
        mask = At<unsigned>(property, 0x84);
        return offset > 0 && mask && !(mask & (mask - 1));
    }
    bool Get(void* obj) const { return (At<unsigned>(obj, offset) & mask) != 0; }
    void Set(void* obj, bool on) const {
        auto& bits = At<unsigned>(obj, offset);
        bits = on ? bits | mask : bits & ~mask;
    }
};
int foldedType;
Flag requested;
struct Fold {
    void* move{};
    float age{};

    void Input(void* m, float now, uint8_t action) {
        if (action == 7) *this = {m, now};
        else if (action != 0 && action != 9) *this = {}; // 9 already tries to pull up
    }
    bool Recent(void* m, float now) const {
        return m == move && now >= age && now - age < H;
    }
} fold;

float Delta(void* pawn) {
    auto world = At<void*>(pawn, 0x9C);
    return world ? At<float>(world, 0xC40) : 0;
}
bool Folding(ub::ScriptCall& c) {
    void* pawn = c.field<void*>(0x3C);
    return c.field<uint8_t>(foldedType) == 1 && Local(pawn) &&
        At<uint8_t>(pawn, 0x4FE) == 3 && Variable(Delta(pawn));
}
void GrabAction(ub::ScriptCall& c) {
    if (Folding(c)) fold.Input(c.self, c.field<float>(0x88), c.local<uint8_t>(0));
    c.original();
}
void GrabEnd(ub::ScriptCall& c) {
    // Only the animation-end decision may use the last forward request.
    // Neutral still aborts shimmy immediately. CanDoMove still has to pass.
    if (fold.move != c.self) return c.original();
    if (fold.Recent(c.self, c.field<float>(0x88)) && Folding(c)) requested.Set(c.self, true);
    fold = {};
    c.original();
}
void GrabStop(ub::ScriptCall& c) {
    if (fold.move == c.self) fold = {};
    c.original();
}

// A tenth active poll puts the stock clock over .15. Only shorten the
// forced-stop range on release. Never suppress acceleration on a press.
bool LongTap(float elapsed, float dt) {
    // An unsampled release may be anywhere in the last poll interval.
    // Use its midpoint so a 140 ms tap still stops at 144 Hz.
    return elapsed - .5f * dt > 9 * H && elapsed < .15f;
}
int accelTime, playerInput, forward, strafe;
// The short-tap clock stops in the air. After a dodge and a running
// jump, the first neutral poll on landing can see only the short run
// between jumps. At stock rate that poll is still in the air. Keep the
// clock until the first grounded stock poll, without holding any input.
struct SideRun {
    void* pawn{};
    int yaw{};
    double run{}, flight{}, until{};
    bool grounded{}, polled{}, released{};

    void Tick(float previous) {
        auto pc = Controller();
        auto p = pc ? At<void*>(pc, 0x1C0) : nullptr;
        if (!p || (At<unsigned>(p, 0x44) & 0x100)) { *this = {}; return; }
        auto move = At<uint8_t>(p, 0x4FE);
        // Dodge uses PlayerGrabbing, so observe it outside PlayerMove.
        if (move == 33) { *this = {p}; return; }
        if (!pawn) return;
        auto world = At<void*>(p, 0x9C);
        if (p != pawn || !world || At<float>(world, 0xC40) != previous ||
            !(previous > 0 && previous < H)) { *this = {}; return; }
        if (flight && !polled) { *this = {}; return; }
        polled = false;
        if (move == 11 && !flight) {
            if (!grounded) { *this = {}; return; }
            yaw = At<int>(pc, 0xF8);
        } else if (!flight) {
            if (move == 1 && At<float>(pc, accelTime) < .15f) grounded = true;
            else if (move != 2 || grounded) *this = {};
            return;
        } else if (move == 1 && !until) {
            int turn = std::abs(int(int16_t(At<unsigned>(pc, 0xF8) - unsigned(yaw))));
            if (run < .15 || turn < 65536/6 || turn > 65536/3) { *this = {}; return; }
            // flight is the start of the sweep that found the ground.
            until = std::ceil(flight / ub::kStockDt) * ub::kStockDt;
        } else if (until ? move != 1 : (move != 11 && move != 2)) { *this = {}; return; }
        flight += previous;
        if (until && flight >= until) *this = {};
    }
};
SideRun sideRun;
void Walk(ub::ScriptCall& c) {
    auto& elapsed = c.field<float>(accelTime);
    auto input = c.field<void*>(playerInput);
    auto pawn = c.field<void*>(0x1C0);
    float dt = c.local<float>(0);
    bool early = false;
    if (sideRun.pawn && sideRun.flight && Local(pawn)) {
        sideRun.polled = true;
        if (!input || pawn != sideRun.pawn || dt != step || At<float>(input, strafe) != 0 ||
            At<float>(input, forward) < 0) sideRun = {};
        else if (sideRun.until) {
            if (At<float>(input, forward) != 0 || !(elapsed > 0 && elapsed < .15f)) sideRun = {};
            else early = true;
        } else if (At<float>(input, forward) == 0) sideRun.released = true;
        else if (sideRun.released) sideRun = {};
        else sideRun.run += dt;
    }
    if ((!early && !LongTap(elapsed, dt)) || !Variable(dt) || !input || !Local(pawn) ||
        At<uint8_t>(pawn, 0x68) != 1 || At<uint8_t>(pawn, 0x4FE) != 1 ||
        At<float>(input, forward) != 0 || At<float>(input, strafe) != 0) return c.original();
    float saved = elapsed;
    elapsed = .15f;
    c.original();
    // An already playing stop may have bypassed the release branch.
    if (elapsed == .15f || (early && elapsed == 0)) elapsed = saved;
}

// Keep the game's ring, including the next-write index used by both the
// springboard and kick queries. Only change when a bin closes.
struct Speeds {
    float average, filter, interval, elapsed;
    int count, index;
    float distance;
    float* times;
    int timeCount, timeCapacity;
    float* distances;
    int distanceCount, distanceCapacity;
};
static_assert(offsetof(Speeds, distances) == 0x28);
struct History {
    Speeds* ring{};
    float lastTime{}, lastDistance{}, interval{};
    double time{}, distance{}, period{};

    void Add(Speeds& s, double speed, float dt) {
        if (s.interval != interval) {
            interval = s.interval;
            // The original comparison is strict, including for exact ties.
            float t = 0;
            int ticks = 0;
            do { t += H; ++ticks; } while (t <= interval);
            period = ticks * ub::kStockDt;
        }
        if (&s != ring || lastTime != s.elapsed || lastDistance != s.distance) {
            ring = &s;
            time = s.elapsed;
            distance = s.distance;
        }
        double rest = dt;
        bool wrote = false;
        while (time + rest >= period - 1e-8) {
            double part = std::fmax(0., period - time);
            s.distances[s.index] = float(distance + speed * part);
            s.times[s.index] = float(time + part);
            if (++s.index == s.count) s.index = 0;
            rest = std::fmax(0., rest - part);
            time = distance = 0;
            wrote = true;
        }
        time += rest;
        distance += speed * rest;
        s.elapsed = lastTime = float(time);
        s.distance = lastDistance = float(distance);
        if (wrote) {
            float lengths = 0, seconds = 0;
            for (int i = 0; i < s.count; ++i) {
                lengths += s.distances[i];
                seconds += s.times[i];
            }
            s.average = lengths / seconds;
        }
    }
} history;

bool __fastcall Sample(void* p, float* seconds) {
    float dt = *seconds;
    if (!Variable(dt) || dt > .4f || !Local(p)) return false;
    auto& s = At<Speeds>(p, 0x570);
    if (!(s.interval > 0 && s.interval <= 60 && s.elapsed >= 0 && s.elapsed <= s.interval + .4f) ||
        !s.times || !s.distances || s.count <= 0 || s.index < 0 || s.index >= s.count ||
        s.count != s.timeCount || s.count != s.distanceCount ||
        s.count > s.timeCapacity || s.count > s.distanceCapacity) return false;
    double x = At<float>(p, 0x100), y = At<float>(p, 0x104);
    history.Add(s, (At<unsigned>(p, 0x41C) & 8) ? std::sqrt(x*x + y*y) : 0., dt);
    return true;
}
void* sample;
uintptr_t sampleDone = 0x12BEF66;
// 12BEE41 follows the move callback and leg rotation. Only the history
// update remains before the epilogue. Leave bots on the native path.
__declspec(naked) void SampleSite() {
    __asm {
        mov ecx, esi
        lea edx, [esp + 1Ch]
        call Sample
        test al, al
        jnz doneSampling
        jmp [sample]
    doneSampling:
        jmp [sampleDone]
    }
}

// AirBarge debits the whole slice before checking the ceiling. Budget
// the same number of full debits, then clip only the last real request.
struct Boost {
    void* pawn{};
    float expected{};
    double total{}, left{}, error{};

    void Spend(void* p, float height, float duration, float& delta, float& remaining) {
        if (p != pawn || remaining != expected || remaining == height) {
            float debit = height / duration * H;
            if (!(debit > 0 && std::isfinite(debit))) { *this = {}; return; }
            pawn = p;
            float rest = height;
            int n = 0;
            do { rest -= debit; ++n; } while (rest > 0);
            total = n * double(debit);
            left = total * remaining / height;
            error = 0;
        }
        if (delta >= left) { delta = float(left); left = 0; }
        else left -= delta;
        // Keep HeightBoostLeft in its original units between updates.
        remaining = float(height * left / total) + delta;
        expected = remaining - delta;
    }
} boost;
bool boostInstalled;
void __fastcall BoundBoost(void* m, float* args) {
    float height = At<float>(m, 0x1F0), duration = At<float>(m, 0x1EC);
    auto p = At<void*>(m, 0x3C);
    if (!boostInstalled || !Variable(args[2]) || !Local(p) || At<uint8_t>(p, 0x4FE) != 85 ||
        !(duration > 0 && duration <= 60 && args[0] > 0 && height >= args[1] && std::isfinite(height))) {
        boost = {};
        return;
    }
    boost.Spend(p, height, duration, args[0], args[1]);
}
void* debitBoost;
// 120917B, ESI = AirBarge, XMM1 = request, XMM2 = remaining boost.
__declspec(naked) void BoostSite() {
    __asm {
        mov ecx, esi
        push [esp + 0C0h]
        sub esp, 8
        movss [esp], xmm1
        movss [esp + 4], xmm2
        mov edx, esp
        call BoundBoost
        xorps xmm0, xmm0
        movss xmm1, [esp]
        movss xmm2, [esp + 4]
        add esp, 12
        jmp [debitBoost]
    }
}
using Move = int(__fastcall*)(void*, void*, void*, float*, void*, unsigned, void*);
Move sweep = (Move)0xC12050;
int __fastcall BoostSweep(void* world, void* edx, void* pawn, float* d, void* rot, unsigned flags, void* hit) {
    if (pawn != boost.pawn) return sweep(world, edx, pawn, d, rot, flags, hit);
    // At large world Z, rounding each short sweep independently costs
    // several units. Carry only roundoff from an unobstructed move.
    float z = At<float>(pawn, 0xF0);
    float request[] = {d[0], d[1], float(std::fmax(0., d[2] + boost.error))};
    int moved = sweep(world, edx, pawn, request, rot, flags, hit);
    float after = At<float>(pawn, 0xF0);
    if (moved && At<float>(hit, 0x20) == 1 && after == z + request[2])
        boost.error += d[2] - (double(after) - z);
    else boost.error = 0;
    return moved;
}

// A slow downward rung can start while the stick is still travelling.
// Only that new rung may give way to the stock fast branch on this poll.
struct Rung {
    void* move{};
    void* ladder{};
    void* clip{};
    float age{};

    bool Matches(void* m, void* l, void* node, float now) const {
        return move == m && ladder == l && clip == node && now >= age && now - age < H;
    }
} rung;
Flag precise, playing;
int animNode, animName;
using Closest = int(__fastcall*)(void*, void*, float);
using StopAnim = void(__fastcall*)(void*, void*, int, float);
Closest closestStep = (Closest)0x12A9FE0;
StopAnim stopAnim = (StopAnim)0x12BAB30;

void ClimbAction(ub::ScriptCall& c) {
    void* m = c.self;
    auto p = c.field<void*>(0x3C);
    auto ladder = c.field<void*>(0x198);
    auto action = c.local<uint8_t>(0);
    if ((action != 8 && action != 10) || !ladder || !Local(p) || !Variable(Delta(p)) ||
        At<uint8_t>(p, 0x4FE) != 21 || (At<unsigned>(p, 0x41C) & 0x20)) {
        if (rung.move == m) rung = {};
        return c.original();
    }
    float age = c.field<float>(0x88);
    bool maxDown = At<uint8_t>(p, 0x505) == 4 && (At<unsigned>(p, 0x41C) & 0x80);
    if (!playing.Get(m) && !precise.Get(m)) {
        rung = {};
        bool idle = At<float>(p, 0x108) == 0;
        c.original();
        if (idle && !maxDown && playing.Get(m) && precise.Get(m) && c.field<void*>(animNode))
            rung = {m, ladder, c.field<void*>(animNode), age};
        return;
    }
    if (!maxDown || !rung.Matches(m, ladder, c.field<void*>(animNode), age) || !playing.Get(m) || !precise.Get(m) ||
        !(c.field<float>(0x148) > 0) || ub::VT(ladder, 0x34C) != uintptr_t(closestStep) ||
        ub::VT(p, 0x468) != uintptr_t(stopAnim) || closestStep(ladder, nullptr, At<float>(p, 0xF0)) <= 4)
        return c.original();

    // The same script tests the rung again and sets up camera and audio.
    // Retire the interrupted step's hand timer before it can flip hands.
    rung = {};
    playing.Set(m, false);
    precise.Set(m, false);
    c.field<float>(0x148) = 0;
    c.field<void*>(animNode) = nullptr;
    c.field<uint64_t>(animName) = 0;
    At<float>(p, 0x108) = 0;
    stopAnim(p, nullptr, 2, .075f);
    c.original();
}

void Pre(float dt) {
    if (playerInput > 0 && dt < H && Variable(dt)) sideRun.Tick(step);
    else sideRun = {};
    step = dt;
    ++frame;
    if (!Variable(dt)) {
        timer = {};
        fall = {};
        fold = {};
        history = {};
        boost = {};
        rung = {};
    }
}

void Ready() {
    auto pawn = ub::FindObject("Class", "TdGame.TdPawn");
    auto move = ub::FindObject("Class", "TdGame.TdMove");
    auto pc = ub::FindObject("Class", "TdGame.TdPlayerController");
    auto world = ub::FindObject("Class", "Engine.WorldInfo");
    if (ub::FieldOffset(pc, "Pawn") != 0x1C0 || ub::FieldOffset(move, "PawnOwner") != 0x3C ||
        ub::FieldOffset(move, "Timer") != 0x148 || ub::FieldOffset(move, "MoveActiveTime") != 0x88 ||
        ub::FieldOffset(pawn, "MovementState") != 0x4FE || ub::FieldOffset(pawn, "Physics") != 0x68 ||
        ub::FieldOffset(pawn, "Location") != 0xE8 || ub::FieldOffset(pawn, "Velocity") != 0x100 ||
        ub::FieldOffset(pawn, "WorldInfo") != 0x9C || ub::FieldOffset(world, "DeltaSeconds") != 0xC40) {
        ub::Log("SKIP MoveTiming: unexpected actor layout");
        return;
    }
    ub::HookFn(0x1206F0A, (void*)DropSite, &compareDrop, "\x0F\x2F\x80\x28\x07\x00\x00", 7, "uncontrolled fall");
    ub::HookFn(0x11F2CF0, (void*)PostMove, (void**)&postMove, "\x0F\x57\xC9\x56\x8B\xF1", 6, "move timers");
    updateVault = ub::FindObject("Function", "TdGame.TdMove_SpeedVault.UpdateVaultMovement");
    if (updateVault)
        ub::HookFn(0xAD1001, (void*)PositionSite, &position, "\x8B\x44\x24\x10\xD9\x44\x24\x08", 8, "vault animation seek");
    else ub::Log("SKIP MoveTiming: no vault update");

    foldedType = ub::FieldOffset(ub::FindObject("Class", "TdGame.TdMove_Grab"), "CurrentFoldedType");
    if (foldedType < 0 || !requested.Find("TdGame.TdMove_Grab.bClimpUpFoldedActionReceived") ||
        ub::FieldOffset(ub::FindObject("Function", "TdGame.TdMove_Grab.HandleMoveAction"), "Action") != 0 ||
        !ub::HookScript("TdGame.TdMove_Grab.StopMove", GrabStop) ||
        !ub::HookScript("TdGame.TdMove_Grab.OnCustomAnimEnd", GrabEnd) ||
        !ub::HookScript("TdGame.TdMove_Grab.HandleMoveAction", GrabAction))
        ub::Log("SKIP MoveTiming: folded grab");

    auto input = ub::FindObject("Class", "Engine.PlayerInput");
    accelTime = ub::FieldOffset(pc, "AccelerationTime");
    playerInput = ub::FieldOffset(pc, "PlayerInput");
    forward = ub::FieldOffset(input, "aForward");
    strafe = ub::FieldOffset(input, "aStrafe");
    const char* walking = "TdGame.TdPlayerController.PlayerWalking.PlayerMove";
    if (accelTime < 0 || playerInput < 0 || forward < 0 || strafe < 0 || ub::FieldOffset(pc, "Rotation") != 0xF4 ||
        ub::FieldOffset(ub::FindObject("Function", walking), "DeltaTime") != 0 || !ub::HookScript(walking, Walk)) {
        playerInput = -1;
        ub::Log("SKIP MoveTiming: walking tap");
    }

    if (ub::FieldOffset(pawn, "ASPollInterval") == 0x578 && ub::FieldOffset(pawn, "ASDistanceData") == 0x598 &&
        ub::Same(sampleDone, "\x5E\x83\xC4\x14\xC2\x04\x00", 7, "speed history return"))
        ub::HookFn(0x12BEE41, (void*)SampleSite, &sample, "\xF3\x0F\x10\x96\x7C\x05\x00\x00", 8, "speed history");
    else ub::Log("SKIP MoveTiming: speed history");

    boostInstalled = ub::HookFn(0x120917B, (void*)BoostSite, &debitBoost, "\x8B\x4E\x3C\x53\xF3\x0F\x5C\xD1", 8, "air barge boost") &&
        ub::PatchCall(0x120930D, 0xC12050, (void*)BoostSweep, "air barge sweep");

    auto climb = ub::FindObject("Class", "TdGame.TdMove_Climb");
    const char* action = "TdGame.TdMove_Climb.HandleMoveAction";
    animNode = ub::FieldOffset(move, "CurrentCustomAnimNode");
    animName = ub::FieldOffset(move, "CurrentCustomAnimName");
    if (animNode < 0 || animName < 0 || ub::FieldOffset(climb, "Ladder") != 0x198 ||
        ub::FieldOffset(ub::FindObject("Function", action), "Action") != 0 ||
        !precise.Find("TdGame.TdMove.bUsePreciseLocation") || !playing.Find("TdGame.TdMove_Climb.bIsPlayingAnimation") ||
        !ub::HookScript(action, ClimbAction))
        ub::Log("SKIP MoveTiming: ladder");
}
} // namespace move_timing
UB_MODULE(move_timing, "MoveTiming", nullptr, move_timing::Ready, move_timing::Pre, nullptr);
