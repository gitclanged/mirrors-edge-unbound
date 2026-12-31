// A move animation can finish in the air. The next input poll sees Walking,
// then the floor check changes it to Falling and clips horizontal speed.
// Keep only the input opportunity. Never defer the fall or queue a key.
#include "../core/script.h"
#include "stock_windows.h"
#if __has_include("engine62.h")
#include "engine62.h"
#endif
#include <cmath>

namespace stock_windows {
using ub::At;
constexpr uint8_t Walk = 1, Fall = 2, Flying = 4, Jump = 11, Slide = 16, Disarm = 18, Dodge = 33, WallKick = 62;
constexpr uint8_t PressJump = 1, PressCrouch = 5;
constexpr uint8_t RightWall = 4, LeftWall = 5, WallJump = 12;
constexpr float reference = float(ub::kStockDt);
struct Speed { float x, y; };

// The first stock poll after the animation is the centre of the opportunity
// when the attack was uniformly distributed within its input interval. The
// animation may finish a little after that interval starts. Compute the
// offset from the playing clip, independently of the current tick length.
double Lead(double duration, double dt) {
    if (!(duration > 0 && std::isfinite(duration))) return 0;
    double lead = duration - (std::ceil(duration / ub::kStockDt) - .5) * ub::kStockDt;
    // Never need an input from an earlier tick. Keep the full duration if
    // rounding to the stock poll would move the start too far into the past.
    return lead > dt ? dt : lead;
}

float step;
struct Window {
    void* pawn{};
    double age{};
    Speed launch{};
    bool fell{}, kick{};
    float vertical{};
    bool reach{};
    double jumpTime{};

    void Advance(float dt) {
        if (reach) jumpTime += dt;
        age += dt;
        if (!(dt > 0 && age < ub::kStockDt) || dt == reference) *this = {};
    }
    bool Airborne(void* who, uint8_t move, uint8_t physics) const {
        return pawn && pawn == who && fell && age >= 0 && age < ub::kStockDt &&
            move == Fall && physics == Fall;
    }
    bool Allows(void* who, uint8_t action, uint8_t move, uint8_t physics) const {
        if (reach && action == PressJump && !(step > 0 && jumpTime + step <= ub::kStockDt)) return false;
        return (action == PressJump || action == PressCrouch) && Airborne(who, move, physics);
    }
};
Window window;
void* reaching;
void* selecting;
void* actionFunction;
// Only for the current call to EngineTick. Input is processed immediately.
// If the kick rejected it but *really ends in air in this same tick*, the
// new move can accept the action before this picture is drawn.
void* pressedOn;
uint8_t pressed;
void Remember(void* pawn, uint8_t action) {
    // ProcessMove checks crouch first. A later jump in the same step
    // must not turn a slide into a full kick jump.
    if (!pressedOn) { pressedOn = pawn; pressed = action; }
}
using SetPhysics = void(__fastcall*)(void*, void*, int, void*, float, float, float);
SetPhysics setPhysics;
bool installed;

// EngineTick supplies undilated seconds. In Engine62 the outer tick is
// still a picture, so check the world step itself on live mode changes.
bool StockStep() {
#if __has_include("engine62.h")
    if (ub::Shared().inStep) return true;
#endif
    return step == reference;
}

// Keep the budget in real seconds, including through Reaction Time ramps.
// The animation reports excess in world seconds, so convert just the part
// of this step that it used. A stock interval then lasts H * dilation in
// the world, even if the next step has a different dilation.
double InitialAge(float worldDt, float realDt, float excess, double length) {
    double toReal = double(realDt) / worldDt;
    return (double(excess) - worldDt) * toReal + Lead(length * toReal, realDt);
}

// Compare with the current local controller, including after a respawn or
// level change. Never follow a saved pawn pointer to establish its identity.
void* LocalController() {
    auto engine = ub::Global<char*>(0x1FF8B20);
    if (!engine || At<int>(engine, 0x2C0) < 1) return nullptr;
    auto players = At<void**>(engine, 0x2BC);
    return players && players[0] ? At<void*>(players[0], 0x40) : nullptr;
}
void* Player() {
    auto pc = LocalController();
    return pc ? At<void*>(pc, 0x1C0) : nullptr;
}
float Delta(void* pawn) {
    auto world = At<void*>(pawn, 0x9C);
    return world ? At<float>(world, 0xC40) : 0;
}
// From a side jump, turning into the dodge can earn maximum acceleration
// for just the unused part of the landing sweep. A fraction of today's
// short sweep has no relation to where contact fell in the original one.
struct SideJump {
    void* pawn{};
    int yaw{};
    Speed launch{};
    double flight{}, speed{};
    bool landed{};
    bool Carried(Speed now) const {
        // A dodge stopped by a wall is an ordinary landing. Require
        // most of the original sideways momentum still to be present.
        float along = launch.x*now.x + launch.y*now.y;
        return 2*along > launch.x*launch.x + launch.y*launch.y;
    }
};
SideJump side;
struct WallRun {
    void* pawn{};
    uint8_t move{};
    double age{};
    float align{};
};
WallRun wall;
int alignOffset;
// WallrunJump uses the dot product of the view and the wall normal.
// At 62 Hz the automatic turn towards the wall tangent has already run
// for at least H at that point. Complete only that part of the turn for
// the impulse. The controller still presents the actual view this tick.
// The game only turns a view that points into the wall: beyond the tangent
// for the wall on the right (facing 1), short of it on the left (facing -1).
int LaunchYaw(int yaw, int tangent, int facing, double age, double align) {
    int delta = int16_t(unsigned(tangent) - unsigned(yaw));
    if (!(age > 0 && age < ub::kStockDt && align > ub::kStockDt) || std::abs(delta) >= 16384 || facing*delta >= 0)
        return yaw;
    double rest = std::pow(1 - ub::kStockDt/align, 1 - age/ub::kStockDt);
    return int16_t(unsigned(yaw) + int(std::round(delta*(1-rest))));
}
void WallLaunch(ub::ScriptCall& c) {
    if (!wall.pawn || StockStep() || wall.pawn != c.field<void*>(0x3C) || wall.pawn != Player())
        return c.original();
    auto normal = At<Speed>(wall.pawn, 0x2A0);
    const int facing = wall.move == RightWall ? 1 : -1;
    int tangent = int(std::atan2(normal.y, normal.x) * (65536 / 6.283185307179586)) + facing*16384;
    auto pc = LocalController();
    int& yaw = At<int>(pc, 0xF8);
    int before = yaw, projected = LaunchYaw(yaw, tangent, facing, wall.age, wall.align);
    wall = {};
    yaw = projected;
    c.original();
    if (pc == LocalController() && yaw == projected) yaw = before;
}
double Remaining(double start, double sweep, double walk, double speed) {
    // A swept hit stops short by 10% of the trace, limited to one unit.
    // Express that clearance in seconds at each of the two sweep lengths.
    auto retreat = [speed](double t) { return t*.1*speed < 1 ? t*.1 : 1/speed; };
    double impact = start + sweep - walk + retreat(sweep) - retreat(ub::kStockDt);
    return std::ceil(impact / ub::kStockDt) * ub::kStockDt - impact;
}
double LandingTime(void* pawn, double original, double walk) {
    if (pawn != side.pawn || !side.landed || StockStep()) return original;
    double dt = Delta(pawn);
    double result = original;
    if (dt == step && dt > walk && side.flight > 0 && side.speed > 0)
        result = Remaining(side.flight, dt, walk, side.speed);
    side = {};
    return result;
}
// A wheel burst can release Use twice in one stock interval. Unreal
// activates the trigger again while it is busy. That second activation
// reaches the output links without asking the pawn to start Interact.
// A single rejected use must still do nothing. Keep only the identity
// of a rejected trigger until the end of this interval, never a key.
struct Use {
    void* event{};
    void* actor{};
    void* pawn{};
    uint8_t mode{};
    bool prior{};
    bool Matches(void* p, void* a, void* e, uint8_t m) const {
        return prior && pawn == p && actor == a && event == e && mode == m;
    }
    void Advance(double dt, double& phase) {
        if (!(dt > 0 && dt < ub::kStockDt)) { *this = {}; phase = 0; return; }
        phase += dt;
        if (phase >= ub::kStockDt) { *this = {}; phase -= ub::kStockDt; }
        else prior = event != nullptr;
    }
};
Use used;
double usePhase;
bool InUseMove(uint8_t m) { return m == 15 || m == Slide || m == 61; }
struct Output {
    uint8_t padding[0x18];
    unsigned flags;
    uint8_t rest[0x10];
};
static_assert(sizeof(Output) == 0x2c);
void* triggerClass;
void* usedClass;
bool UseLayout() {
    auto notify = ub::FindObject("Function","TdGame.TdPawn.NotifyActivateUsed");
    triggerClass = ub::FindObject("Class","TdGame.TdTrigger");
    usedClass = ub::FindObject("Class","TdGame.SeqEvent_TdUsed");
    auto impulse = ub::FindObject("BoolProperty","Engine.SequenceOp.SeqOpOutputLink.bHasImpulse");
    auto outputs = ub::FindObject("ArrayProperty","Engine.SequenceOp.OutputLinks");
    auto inner = outputs ? At<void*>(outputs,0x84) : nullptr;
    return notify && triggerClass && usedClass && impulse && inner &&
        ub::FieldOffset(notify,"InOriginator") == 0 && ub::FieldOffset(notify,"UsedEvent") == 4 &&
        ub::FieldOffset(usedClass,"OutputLinks") == 0x94 &&
        ub::FieldOffset(usedClass,"TriggerCount") == 0xD0 &&
        ub::FieldOffset(usedClass,"QueuedActivations") == 0xE8 &&
        At<int>(impulse,0x64) == 0x18 && At<unsigned>(impulse,0x84) == 1 &&
        At<int>(inner,0x48) == sizeof(Output);
}
void RejectUse(ub::ScriptCall& c, void* a, void* e, uint8_t mode) {
    // The engine has already checked aim, range, enabled state, cooldown
    // and the use limit. Preserve only links it actually selected.
    auto links = At<Output*>(e,0x94);
    int count = At<int>(e,0x98);
    int before = At<int>(e,0xD0);
    if (!links || count < 1 || count > 32 || before <= 0) return c.original();
    unsigned mask = 0;
    for (int i = 0; i < count; ++i) mask |= (links[i].flags & 1) << i;
    bool repeat = used.Matches(c.self,a,e,mode);
    used = {};
    c.original();
    // NotifyActivateUsed rolls back TriggerCount if it refused Interact.
    // A second activation already in Unreal's own list needs no help.
    if (!mask || At<int>(e,0xD0) != before-1 || At<int>(e,0xEC) != 0 ||
        c.field<uint8_t>(0x4FE) != mode || At<Output*>(e,0x94) != links ||
        At<int>(e,0x98) != count) return;
    if (!repeat) { used = {e,a,c.self,mode}; return; }
    for (int i = 0; i < count; ++i) links[i].flags |= (mask >> i) & 1;
}
void UseAction(ub::ScriptCall& c) {
    uint8_t mode = c.field<uint8_t>(0x4FE);
    if (!installed || StockStep() || !(step > 0 && step < reference) ||
        !InUseMove(mode) || c.self != Player()) return c.original();
    auto a = c.local<void*>(0), e = c.local<void*>(4);
    if (!ub::IsA(a,triggerClass) || !ub::IsA(e,usedClass)) return c.original();
    RejectUse(c,a,e,mode);
}
// A roll counts if crouch went down within 0.2 s of the landing. After one press the game ignores the key for 0.6 s. The original looks at it once
// per tick, so it mostly never sees a finger that brushes the trigger for a few milliseconds. At 500 Hz every touch is seen, uses up those 0.6 s and
// the real pull after it does nothing. So a touch shorter than a stock tick uses up nothing here, and the real press always counts. The game's own
// look stays as it is: this only ever adds rolls. In doubt it was a brush: the length is counted from the first look to the last. 13 ticks (0.21 s) is how long a press stays good at 62 Hz.
struct RollPress {
    void* pawn{};
    float now{}, at{}, before{};                              // world time, of the press that counts, and of the one before it
    double held{};                                            // real time since the key went down
    bool down{}, counts{};
    void Poll(void* who, bool key, float time, double dt) {
        if (pawn != who || time < now) *this = {who, time, time - 10, time - 10, 1, key, false};
        now = time;
        if (key && !down) {
            held = 0; before = at;
            counts = at + .6f < now;
            if (counts) at = now;
        } else if (key) held += dt;
        else if (down && counts && held < ub::kStockDt) at = before;
        down = key;
    }
    bool Fresh(float time) const { return at + float(13*ub::kStockDt) > time; }
};
RollPress roll;
int rollTime = -1, duck = -1, worldTime = -1;
constexpr uint8_t LongFall = 72;                              // nothing is looked at during a deadly fall
float Now(void* pawn) { auto world = At<char*>(pawn, 0x9C); return world ? At<float>(world, worldTime) : 0; }
void WatchRoll(float dt) {
    if (rollTime < 0) return;
    auto pc = LocalController(); auto pawn = pc ? At<void*>(pc, 0x1C0) : nullptr;
    if (!pawn || StockStep() || !(step > 0 && step < reference)) { roll = {}; return; }   // longer ticks look no more often than the original
    if (At<uint8_t>(pawn, 0x4FE) != LongFall) roll.Poll(pawn, At<uint8_t>(pc, duck) != 0, Now(pawn), dt);
}
void SkillRoll(ub::ScriptCall& call) {
    if (call.self == Player()) WatchRoll(0);                  // a press of this very tick counts for a landing in it
    float& pressedAt = At<float>(call.self, rollTime);
    const float was = pressedAt, now = Now(call.self);
    const bool help = !StockStep() && roll.pawn == call.self && !(was + .2f > now) && roll.Fresh(now);
    if (help) pressedAt = now;
    call.original();
    if (help) pressedAt = was;
}

void Pre(float dt) {
    pressedOn = nullptr;
    step = dt;
    if (StockStep() || (used.pawn && used.pawn != Player())) used = {};
    if (reaching && (StockStep() || !(dt > 0) || reaching != Player())) reaching = nullptr;
    if (wall.pawn && (StockStep() || !(dt > 0) || wall.pawn != Player())) wall = {};
    if (side.pawn && (StockStep() || !(dt > 0) || side.pawn != Player())) side = {};
    if (window.pawn && (StockStep() || !(dt > 0) || window.pawn != Player())) window = {};
}
void Post(float) {
    WatchRoll(step);
    used.Advance(StockStep() ? 0 : step, usePhase);
    pressedOn = nullptr;
    if (wall.pawn) {
        wall.age += step;
        if (wall.age >= ub::kStockDt || wall.pawn != Player() ||
            At<uint8_t>(wall.pawn, 0x4FE) != wall.move || Delta(wall.pawn) != step) wall = {};
    }
    if (side.pawn) {
        auto p = Player();
        if (side.landed || p != side.pawn || (At<unsigned>(p, 0x44) & 0x100) ||
            At<uint8_t>(p, 0x68) != Fall || Delta(p) != step) side = {};
        else side.flight += step;
    }
    if (!window.pawn) return;
    auto pawn = Player();
    if (pawn != window.pawn || (At<unsigned>(pawn, 0x44) & 0x100)) { window = {}; return; }
    window.Advance(Delta(pawn) > 0 ? step : 0);
}
// A missed weapon pickup plays the disarm clip using Flying physics even
// when begun over empty space. Other flying moves can be climbing a ledge.
bool Candidate(uint8_t move, uint8_t physics) {
    return (physics == Fall && move != Walk) || (move == Disarm && physics == Flying);
}
// Observe the pawn's animation dispatch, including loss of root motion.
// A clip finishing while already walking, or after a real landing, cannot
// open a window. A weapon animation alone need not change the move at all.
void Finish(ub::ScriptCall& c, bool end) {
    auto pawn = c.self;
    if (!installed || StockStep() || !(step > 0) || pawn != Player() ||
        !Candidate(c.field<uint8_t>(0x4FE), c.field<uint8_t>(0x68))) return c.original();
    bool kick = c.field<uint8_t>(0x4FE) == WallKick;
    bool reach = pawn == reaching && c.field<uint8_t>(0x4FE) == Disarm;
    float dt = Delta(pawn), excess = end ? c.local<float>(8) : 0;
    auto node = (kick || reach) && end ? c.local<void*>(0) : nullptr;
    auto clip = node ? At<void*>(node, 0x118) : nullptr;
    double rate = clip ? double(At<float>(node, 0xC4)) * At<float>(clip, 0x58) : 0;
    double length = rate > 0 ? At<float>(clip, 0x50) / rate : 0;
    c.original();
    if (dt > 0 && excess >= 0 && excess <= dt &&
        At<uint8_t>(pawn, 0x4FE) == Walk && At<uint8_t>(pawn, 0x68) == Walk) {
        // Post will account for this step. Only the part after the animation
        // ended belongs to the window, even when step lengths vary.
        window = {pawn, InitialAge(dt, step, excess, length), At<Speed>(pawn, 0x100), false, kick,
                  At<float>(pawn, 0x108)};
        // For a missed reach after a kick charge whole input intervals,
        // including this one even if nobody pressed jump. The next poll
        // is native Walking, so reserve room for it before offering this
        // one. The animation clock alone can admit three polls at 144 Hz.
        bool crossing = window.age >= 0 && 2.*step <= ub::kStockDt;
        if (reach) {
            window.reach = true;
            window.jumpTime = crossing ? 0 : -step;
        }
        if ((kick || reach) && pressedOn == pawn && step < reference && window.age >= 0 &&
            (!reach || pressed != PressJump || crossing)) {
            auto manager = At<void*>(pawn, 0x5EC);
            pressedOn = nullptr;
            if (manager && ub::VT(manager, 0xF4) == 0x114AB80) {
                alignas(8) uint8_t args[16]{pressed};
                using Process = void(__thiscall*)(void*, void*, void*, void*);
                ((Process)ub::VT(manager, 0xF4))(manager, actionFunction, args, nullptr);
            }
        }
    }
}
void AnimEnd(ub::ScriptCall& c) { Finish(c, true); }
void RootEnd(ub::ScriptCall& c) { Finish(c, false); }
void Landed(ub::ScriptCall& c) {
    if (c.self == reaching) reaching = nullptr;
    if (c.self == pressedOn) pressedOn = nullptr;
    if (c.self == window.pawn) window = {};
    if (c.self == side.pawn && side.pawn) {
        auto pc = LocalController();
        if (pc && Player() == c.self && !StockStep()) {
            int turn = std::abs(int(int16_t(At<unsigned>(pc, 0xF8) - unsigned(side.yaw))));
            auto v = c.field<Speed>(0x100);
            if (turn >= 65536/6 && turn <= 65536/3 && side.Carried(v)) {
                float z = c.field<float>(0x108);
                side.speed = std::sqrt(v.x*v.x + v.y*v.y + z*z);
                side.landed = true;
            }
        }
    }
    c.original();
}
void WalkAction(ub::ScriptCall& c) {
    // The walk has already stopped. Its input handler only resets its idle timer.
    if (!selecting || selecting != c.field<void*>(0x3C)) c.original();
}
void SetMove(ub::ScriptCall& c) {
    auto p = c.self;
    uint8_t next = c.local<uint8_t>(0);
    if (p == reaching) reaching = nullptr;
    // A reach out of an airborne kick can end at rest. A subsequent
    // falling sweep would build enough speed to change a vertical jump
    // to a running jump. Do not import the earlier kick's velocity.
    if (next == Disarm && p == window.pawn && window.kick) reaching = p;
    if (side.pawn == p && !side.landed && next != Fall) side = {};
    if (p != window.pawn) {
        if (installed && (next == RightWall || next == LeftWall) && !StockStep() && p == Player()) {
            c.original();
            auto moves = At<void**>(p, 0x5FC);
            if (c.field<uint8_t>(0x4FE) == next && moves && At<int>(p, 0x600) > 40 && moves[40])
                wall = {p, next, 0, At<float>(moves[40], alignOffset)};
            return;
        }
        if (installed && next == Dodge && !StockStep() && c.field<uint8_t>(0x4FE) == Walk &&
            c.field<uint8_t>(0x68) == Walk && p == Player()) {
            int yaw = c.field<int>(0xF8);
            c.original();
            if (c.field<uint8_t>(0x4FE) == Dodge) side = {p, yaw, c.field<Speed>(0x100)};
            return;
        }
        return c.original();
    }
    auto& move = c.field<uint8_t>(0x4FE);
    if (selecting == p) {
        // The move manager made its choice. Stop the real Falling move, not
        // the already stopped Walking move, even if SetMove refuses the jump.
        move = Fall;
        selecting = nullptr;
        float vertical = window.vertical;
        window = {};
        c.original();
        // Slide doesn't choose its own physics. Let this very tick's
        // walking sweep find the gap and run Slide.StopMove as at 62 Hz.
        if (move == Slide) {
            // Its first tick normalizes the full velocity before taking
            // the horizontal component. The first floor check zeroed Z.
            c.field<float>(0x108) = vertical;
            setPhysics(p, nullptr, Walk, nullptr, 0, 0, 1);
        }
        return;
    }
    if (!window.fell && move == Walk && next == Fall && c.field<uint8_t>(0x68) == Fall) window.fell = true;
    else window = {};
    c.original();
}
void Choose(ub::ScriptCall& c, void* p) {
    auto& move = At<uint8_t>(p, 0x4FE);
    // The stock decision precedes walking friction and the fall's speed
    // cap or reversal check. CanDoMove and the selected move both need
    // the velocity at animation exit, including after a backward stumble.
    auto& velocity = At<Speed>(p, 0x100);
    Speed before = velocity;
    velocity = window.launch;
    selecting = p;
    move = Walk;
    c.original();
    if (selecting) {
        if (move == Walk) move = Fall;
        selecting = nullptr;
    }
    if (move == Fall) velocity = before;
}
void Action(ub::ScriptCall& c) {
    if (!installed || selecting || StockStep()) return c.original();
    uint8_t action = c.local<uint8_t>(0);
    if (action != PressJump && action != PressCrouch) return c.original();
    auto p = Player();
    if (!p || At<void*>(p, 0x5EC) != c.self) return c.original();
    auto& move = At<uint8_t>(p, 0x4FE);
    if ((move == WallKick && At<uint8_t>(p, 0x68) == Fall) ||
        (move == Disarm && p == reaching && At<uint8_t>(p, 0x68) == Flying)) {
        auto prior = move;
        c.original();
        if (move == prior) Remember(p, action);
        return;
    }
    if (!window.Allows(p, action, move, At<uint8_t>(p, 0x68))) return c.original();
    Choose(c, p);
}
// The controller checks for Falling before looking for a nearby weapon.
// Keep its original inventory, aim, disarm and button checks.
void Weapon(ub::ScriptCall& c) {
    if (!installed || selecting || StockStep() || !window.pawn ||
        c.self != LocalController()) return c.original();
    auto p = c.field<void*>(0x1C0);
    if (!p || !window.Airborne(p, At<uint8_t>(p, 0x4FE), At<uint8_t>(p, 0x68))) return c.original();
    Choose(c, p);
}
void Ready() {
    if (!ub::CfgBool("Rate", "StockWindows", true)) return;
#if !__has_include("engine62.h")
    // Builds without live mode selection can bypass installation altogether.
    if (ub::CfgInt("Rate", "EngineRate", 0) == 62) {
        ub::Log("StockWindows: off for EngineRate=62");
        return;
    }
#endif
    auto pawn = ub::FindObject("Class", "TdGame.TdPawn");
    auto actorMove = ub::FindObject("Class", "TdGame.TdMove");
    auto wallRun = ub::FindObject("Class", "TdGame.TdMove_WallRun");
    alignOffset = wallRun ? ub::FieldOffset(wallRun,"LookAlongWallInterpolationTime") : -1;
    auto controller = ub::FindObject("Class", "Engine.Controller");
    auto world = ub::FindObject("Class", "Engine.WorldInfo");
    auto node = ub::FindObject("Class", "Engine.AnimNodeSequence");
    auto clip = ub::FindObject("Class", "Engine.AnimSequence");
    auto anim = ub::FindObject("Function", "TdGame.TdPawn.OnAnimEnd");
    actionFunction = ub::FindObject("Function", "TdGame.TdPlayerMoveManager.HandleMoveAction");
    auto change = ub::FindObject("Function", "TdGame.TdPawn.SetMove");
    if (!pawn || !actorMove || !controller || !world || !node || !clip || !anim || !actionFunction || !change ||
        ub::FieldOffset(node,"AnimSeq") != 0x118 || ub::FieldOffset(node,"Rate") != 0xC4 ||
        ub::FieldOffset(clip,"SequenceLength") != 0x50 || ub::FieldOffset(clip,"RateScale") != 0x58 ||
        ub::FieldOffset(anim,"SeqNode") != 0 || At<WORD>(actionFunction, 0xA2) > 16 ||
        ub::FieldOffset(pawn,"MovementState") != 0x4FE || ub::FieldOffset(pawn,"Physics") != 0x68 ||
        ub::FieldOffset(pawn,"MoveManager") != 0x5EC || ub::FieldOffset(pawn,"Velocity") != 0x100 ||
        ub::FieldOffset(pawn,"Rotation") != 0xF4 ||
        ub::FieldOffset(controller,"Rotation") != 0xF4 || alignOffset < 0 ||
        ub::FieldOffset(pawn,"Floor") != 0x2A0 || ub::FieldOffset(pawn,"Moves") != 0x5FC ||
        ub::FieldOffset(pawn,"WorldInfo") != 0x9C || ub::FieldOffset(world,"DeltaSeconds") != 0xC40 ||
        ub::FieldOffset(actorMove,"PawnOwner") != 0x3C || ub::FieldOffset(controller,"Pawn") != 0x1C0 ||
        ub::FieldOffset(anim,"ExcessTime") != 8 || ub::FieldOffset(actionFunction,"Action") != 0 ||
        ub::FieldOffset(change,"NewMove") != 0) {
        ub::Log("SKIP StockWindows: unexpected script layout");
        return;
    }
    // TdPlayerPawn inherits TdPawn::setPhysics. Check its virtual slot
    // before installing any hooks that can select a slide.
    auto slot = ub::Global<uintptr_t>(0x1D29130 + 0x1E0);
    if (slot != 0x12B0CA0) {
        ub::Log("SKIP StockWindows: unexpected setPhysics slot");
        return;
    }
    setPhysics = (SetPhysics)slot;
    // HookScript verifies the original Func and the script dispatch call.
    // Leave all callbacks inert unless every hook is present.
    installed = ub::HookScript("TdGame.TdPlayerPawn.Landed", Landed) &&
        ub::HookScript("TdGame.TdMove_WallrunJump.StartMove", WallLaunch) &&
        ub::HookScript("TdGame.TdMove_Walking.HandleMoveAction", WalkAction) &&
        ub::HookScript("TdGame.TdPawn.SetMove", SetMove) &&
        ub::HookScript("TdGame.TdPlayerMoveManager.HandleMoveAction", Action) &&
        ub::HookScript("TdGame.TdPlayerController.PressedSwitchWeapon", Weapon) &&
        ub::HookScript("TdGame.TdPawn.OnCeaseRelevantRootMotion", RootEnd) &&
        ub::HookScript("TdGame.TdPawn.OnAnimEnd", AnimEnd);
    if (installed) {
        landingTime = LandingTime;
        if (!UseLayout() || !ub::HookScript("TdGame.TdPawn.NotifyActivateUsed", UseAction))
            ub::Log("SKIP StockWindows: unexpected use layout");
        else ub::Log("StockWindows: repeated use");
        const int time = ub::FieldOffset(pawn, "RollTriggerTime"), key = ub::FieldOffset(ub::FindObject("Class", "Engine.PlayerController"), "bDuck"),
                  clock = ub::FieldOffset(world, "TimeSeconds");
        if (time < 0 || key < 0 || clock < 0 || !ub::HookScript("TdGame.TdPawn.CanSkillRoll", SkillRoll)) ub::Log("SKIP StockWindows: unexpected roll layout");
        else { duck = key; worldTime = clock; rollTime = time; }
    }
    ub::Log("StockWindows: %s", installed ? "wall kick and airborne animation exits" : "disabled");
}
} // namespace stock_windows
UB_MODULE(stock_windows, "StockWindows", nullptr, stock_windows::Ready, stock_windows::Pre, stock_windows::Post);
