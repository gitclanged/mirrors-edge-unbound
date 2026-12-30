// TdPawn walking, jumping, wall running and climbing. Keep the engine's sweeps, hit
// responses, mode changes and speed caps. At large coordinates a whole tick's
// movement can round to zero when stored back to the float Location.
#include "../core/script.h"
#include <cmath>
#include <cfloat>
#include "stock_windows.h"

namespace {
using ub::At;
constexpr double H = ub::kStockDt;
constexpr int Walk = 1, Fall = 2, Fly = 4, Wall = 12, Climb = 13;
struct Vec {
    float v[3];
    float& operator[](int i) { return v[i]; }
    float operator[](int i) const { return v[i]; }
};
bool Same(Vec a, Vec b, int axes = 3) {
    for (int i = 0; i < axes; ++i) if (a[i] != b[i]) return false;
    return true;
}
double Speed(Vec a) { return std::sqrt((double)a[0]*a[0] + (double)a[1]*a[1]); }

// Extend one stock step v1 = v + H*a(v), dx = H*v1 to real time. For an
// affine acceleration with derivative m this is the fractional geometric sum.
// Express dx in terms of the local acceleration to avoid large terminal speeds.
struct Motion { double speed, distance; };
Motion Advance(double v, double a, double m, double dt) {
    if (dt == H) return {v + H*a, H*(v + H*a)};
    if (std::abs(m) < 1e-7) return {v + a*dt, dt*(v + a*(dt + H)*0.5)};
    double q = 1 + m*H;
    if (q <= 0) return {v + H*a, dt*(v + H*a)};
    double t = std::expm1(std::log1p(m*H) * (dt/H)) / m;
    return {v + a*t, v*dt + a*(q*t - dt)/m};
}

// The stock brake stops before moving on the first step below speed 10.
// Preserve the distance of the preceding full steps, including at low rates.
Motion Brake(double speed, double friction, double strength, double dt) {
    double m = -2*friction*strength;
    if (!(speed > 0) || 1 + m*H <= 0) return {};
    Motion b = Advance(speed, m*speed, m, dt);
    if (b.speed >= 10) return b;
    if (speed <= 10 || m >= 0) return {};
    double limit = H * std::log(10/speed) / std::log1p(m*H);
    return {0, Advance(speed, m*speed, m, H*std::floor(limit/H)).distance};
}

struct Remainder {
    double xyz[3];
    Vec Request(Vec delta) const {
        for (int i = 0; i < 3; ++i) delta[i] = (float)(delta[i] + xyz[i]);
        return delta;
    }
    void Record(Vec from, Vec to, Vec delta) {
        for (int i = 0; i < 3; ++i) xyz[i] += delta[i] - ((double)to[i] - from[i]);
    }
};
double Steep(Vec n) { double flat = std::sqrt((double)n[0]*n[0] + (double)n[1]*n[1]); return flat > 0.7042 ? flat : 0; }     // too steep to walk on (Z below 0.71): a wall
bool Deleted(const void* p) {
    return (At<unsigned>(p, 0x3C) & 0x40) || (At<unsigned>(p, 0x40) & 0x1000000);
}
bool Teleported(const void* p) { return (At<unsigned>(p, 0x44) & 0x100) != 0; }
Vec& Location(void* p) { return At<Vec>(p, 0xE8); }
Vec& Velocity(void* p) { return At<Vec>(p, 0x100); }
int Mode(void* p) { return At<uint8_t>(p, 0x68); }
bool RootDriven(void* p) {
    unsigned flags = At<unsigned>(p, 0x1E4);
    if (flags & 0x40000) return false;
    if (flags & 0x20000) return true;
    void* mesh = At<void*>(p, 0x364);
    if (!mesh || At<uint8_t>(mesh, 0x43D) == 2) return false;
    int mode = At<uint8_t>(mesh, 0x43C);
    return mode == 1 || mode == 3;
}

// Sliding down something too steep to stand on. The original (012C0980) takes the distance it covered in a tick along the surface as the speed
// across, and twice that less the speed before as the speed down. At 62 Hz every tick touches the surface, and with a = flat and b = upright part of
// its normal the player gains a*b*g/(1 + b*b) across, a third less than on ice at 45 degrees. Shorter ticks touch it only now and then, and the few
// hundredths of a unit the game keeps between the player and the surface decided about the speed: 30 % too fast, or stuck at the top.
// So count what the free ticks between two touches gain, and take the same part of it away.
struct Slide {
    bool on;
    double since;                                             // time since the last touch
    double gain[2];                                           // speed gained since then, down the slope and along it (apart from gravity)
    Vec normal;
    void Tick(const Vec& initial, const Vec& wanted, double dt) {         // every tick: wanted is the speed in the middle of it
        if (!on) return;
        since += dt;
        const double flat = std::hypot((double)normal[0], (double)normal[1]), x = 2.*(wanted[0] - initial[0])/flat, y = 2.*(wanted[1] - initial[1])/flat;
        gain[0] += x*normal[0] + y*normal[1]; gain[1] += y*normal[0] - x*normal[1];
    }
    // The speed after a touch. time: how much of the move was free.
    Vec Touch(const Vec& initial, const Vec& wanted, Vec n, double time, double dt) {
        // Right after a touch the game may take the player for stuck in the surface, and gives a normal that is a few degrees off.
        if (on && !(time > 0) && since < 3*H) {
            double same = 0, was = 0, is = 0; for (int i = 0; i < 3; ++i) { same += (double)n[i]*normal[i]; was += (double)normal[i]*normal[i]; is += (double)n[i]*n[i]; }
            if (same > 0.995*std::sqrt(was*is)) n = normal;
        }
        const double flat = std::hypot((double)n[0], (double)n[1]), size = std::hypot(flat, (double)n[2]), a = flat/size, b = n[2]/size, x = n[0]/flat, y = n[1]/flat;
        const double gravity = std::fmax(0, 2*((double)initial[2] - wanted[2])/dt), lost = b*b/(1 + b*b);
        const bool first = !on || since > 4*H;               // a player who only just left the surface would still touch it at 62 Hz
        if (first) { *this = {true, dt, {}, n}; Tick(initial, wanted, 0); since = H; }
        double out = wanted[0]*x + wanted[1]*y, along = wanted[1]*x - wanted[0]*y, up, into = -(a*out + b*wanted[2]);
        if (first && into > 2*b*gravity*H) {                  // a real impact: what is left of it goes with the next touch
            out += (1 - time)*into*a; up = wanted[2] + (1 - time)*into*b;
            if (up < initial[2]) up = 2*up - initial[2];
        } else {
            out = 2*out - (initial[0]*x + initial[1]*y); along = 2*along - (initial[1]*x - initial[0]*y);
            into = std::fmax(0, -(a*out + b*(2.*wanted[2] - initial[2])));
            out += a*into - lost*(gain[0] + a*std::fmin(into, b*gravity*since));
            along -= gain[1]/2; up = -out*a/b;
        }
        on = true; since = 0; gain[0] = gain[1] = 0; normal = n;
        return {{(float)(out*x - along*y), (float)(out*y + along*x), (float)up}};
    }
};
struct Input {
    unsigned tick;
    bool sprint, startsSprint;
    Vec acceleration;
    float forward, strafe;
    int turn;
};
struct History {
    void* pawn;
    void* world;
    void* outer;
    uint64_t name;
    unsigned tick;
    int mode;
    Vec location;
    Remainder error;
    Input input;
    double launchLeft, boostLeft, airLeft, airLimit;
    Vec boost;
    bool sideBoost;
    double clock, wallAt, stepAt;                             // pawn time, and when it last touched a wall or stepped onto something while walking
    bool wall, step;
    Slide slide;
    Vec wallNormal;
    Vec gain;                                                 // what one stock tick would add to the speed, right after touching a wall
    double bridge;                                            // time left of an edge that one stock tick steps over
};
unsigned g_tick;
DWORD g_thread;
bool g_installed;
float g_least = 0.0003f;                                      // the shortest step the game computes, see Early
void PreTick(float dt) { g_thread = GetCurrentThreadId(); ++g_tick; g_least = dt > 0 && dt < H ? (float)(0.0003*dt/H) : 0.0003f; }

// Directly indexed by UObject index. A collision only evicts old data. Never
// dereference a cached pawn, even to check whether it is still alive.
History& GetHistory(void* p) {
    static History slots[2048];
    History& s = slots[At<unsigned>(p, 4) % _countof(slots)];
    void* world = At<void*>(p, 0x9C);
    void* outer = At<void*>(p, 0x28);
    uint64_t name = At<uint64_t>(p, 0x2C);
    if (s.pawn != p || s.world != world || s.outer != outer || s.name != name ||
        g_tick - s.tick > 1 || s.mode != Mode(p) || !Same(s.location, Location(p)) ||
        Teleported(p) || Deleted(p)) {
        s = {};
        s.pawn = p;
        s.world = world;
        s.outer = outer;
        s.name = name;
        s.mode = Mode(p);
        s.location = Location(p);
    }
    s.tick = g_tick;
    return s;
}

// One stack record for each native physics call. Landing can synchronously
// start walking, or a touch callback can move another pawn.
struct Step {
    void* pawn;
    History* history;
    float dt;
    int mode;
    bool player;                                              // the player's own falling (012C0980), not that of the others
    Vec initial, requested, before, end, travel, target, flow;
    double boostTime;
    Remainder error;
    bool attempted, clean, brake, matched, boost, blocked;
    Vec normal, wanted, gained;                               // gained: what one stock tick would add to the speed
    Vec start, asked;                                         // where the tick began, and the way it wanted to go
    double push[2], pushed[2]; Vec out;                                      // moved back from what it touched, by the step-up (0.1 unit each)
    float time;                                               // how much of the first move was free
    bool touch;                                               // the last move forward started exactly at a face and did not get away from it
    bool lifted, stuck;                                       // went up a step; and something stood in the way up there too
    bool asks, hold; double holdZ;                            // hold: come down at this height, where a stock tick would
};
thread_local Step* g_step;
thread_local bool g_reference;

using Physics = void(__fastcall*)(void*, void*, float, int);
Physics oWalk, oFall, oParentFall, oWall, oClimb, oFly;
bool Valid(const Step& s, void* p) {
    return s.pawn == p && !Deleted(p) && !Teleported(p) && Mode(p) == s.mode &&
           s.history->pawn == p && s.history->mode == s.mode &&
           s.history->world == At<void*>(p, 0x9C);
}

// Touching a wall leaves the pawn a few hundredths of a unit further out. The engine divides that by the tick, so at 1000 Hz it
// becomes 70 units/s away from the wall: standing at a wall turns into slow bouncing and wall climbs start late.
// A blocked move gives no speed away from what blocked it, beyond the speed that was there before. Away means along its normal: whoever
// slides down a steep roof also moves out sideways, and has to.
Vec Unbounce(Vec v, Vec wanted, Vec normal) {
    if (!Steep(normal)) return v;                             // floor or ceiling
    double out = 0, had = 0, size = 0;
    for (int i = 0; i < 3; ++i) { out += (double)v[i]*normal[i]; had += (double)wanted[i]*normal[i]; size += (double)normal[i]*normal[i]; }
    out = (out - (had > 0 ? had : 0))/size;
    if (out > 0) for (int i = 0; i < 3; ++i) v[i] = (float)(v[i] - out*normal[i]);
    return v;
}
// Slides pays the difference between the original's tick and ours, see Slide. Also in the way: a wall at the foot of the roof?
bool Slides(Step& s, void* p) {
    const Vec n = s.normal; const Vec& w = s.wanted; History& h = *s.history;
    const double flat = std::hypot((double)n[0], (double)n[1]), size = std::hypot(flat, (double)n[2]);
    if (!s.player || !(s.dt < H) || flat < 0.1*size || n[2] < 0.1*size || w[2] >= 0) return false;
    const double into = -((double)w[0]*n[0] + (double)w[1]*n[1] + (double)w[2]*n[2])/size;
    if (into <= 0) return false;
    double asked = 0, went = 0, big = 0;
    for (int i = 0; i < 3; ++i) {
        const double slide = (w[i] + into*n[i]/size)*s.dt; asked += slide*slide; went += slide*((double)Location(p)[i] - s.start[i]);
        big = std::fmax(big, std::abs((double)Location(p)[i]));
    }
    if (asked > std::pow(0.03 + 4*big*FLT_EPSILON, 2) && went < 0.5*asked) { h.slide = {}; return false; }
    const Vec now = h.slide.Touch(s.initial, w, n, s.time, s.dt);
    // The game goes on with 2*v - (vx, vy it just measured, vz before) if v is faster down than before or the player was rising, else with v.
    Vec& v = Velocity(p);
    const Vec last = {{v[0], v[1], s.initial[2]}};
    const bool twice = now[2] < s.initial[2] || s.initial[2] >= 0;
    for (int i = 0; i < 3; ++i) v[i] = twice ? (float)(((double)now[i] + last[i])/2) : now[i];
    return true;
}
// Running into a wall at less than 45 degrees keeps the whole speed and turns it along the wall (TdPawn slide, 012B7860). While the
// player keeps pushing, every stock tick turns the speed gained towards the wall the same way. That gain depends on the length of a
// tick, so give the share of it that belongs to the time since the last touch.
//   wanted = speed this tick asked for, gained = speed one stock tick would add, age = time since the last touch (none: first contact)
Vec Scrape(Vec v, Vec initial, Vec wanted, Vec gained, Vec normal, double age) {
    double n = Steep(normal);
    if (!n) return v;
    double nx = normal[0]/n, ny = normal[1]/n, tx = -ny, ty = nx, along = v[0]*tx + v[1]*ty;
    if (along < 0) { tx = -tx; ty = -ty; along = -along; }
    double wn = -(wanted[0]*nx + wanted[1]*ny), wt = wanted[0]*tx + wanted[1]*ty;
    // The distance covered says little about speed at this scale. It only counts when something really stood in the way.
    if (along > 0.8*wt) along = wt;
    if (age > 1.5*H) {
        double full = std::hypot(wn, wt);
        if (wn > 0 && wt > 0.707*full && full > along) along = full;
    } else {
        double push = -(gained[0]*nx + gained[1]*ny), run = (initial[0] + gained[0])*tx + (initial[1] + gained[1])*ty, full = std::hypot(push, run);
        if (push > 0 && run > 0.707*full) along += (full - run) * (age < H ? age/H : 1);
    }
    v[0] = (float)(tx*along); v[1] = (float)(ty*along);
    return v;
}
// Walking onto a curb, a stair or a rising floor: the engine lifts the pawn, moves it the whole way and sets it down (012B7860). Each time that
// costs a fixed 0.1 unit away from what it touched, however short the tick is. Divided by the tick this was 60 units/s at 600 Hz instead of 6, and
// the front of a curb is as steep as a wall, so Scrape took all the speed towards it. If the pawn got where it wanted to go, nothing stood in the
// way: keep the speed, less what the original loses in one stock tick. Several touches within one stock tick share that.
double Share(const Step& s) { return s.dt < H ? s.dt/H : 1; }
bool There(const Step& s, void* p) {
    if (!s.asks || (s.blocked && (!s.lifted || s.stuck))) return false;
    Vec at = Location(p); double miss[2], big = 0;
    for (int i = 0; i < 2; ++i) {
        miss[i] = (double)at[i] - s.start[i] - s.asked[i] - Share(s)*s.pushed[i];
        big = std::fmax(big, std::abs((double)at[i]));
    }
    // up to three moves, each rounded to the grid of a float at this place in the world
    return std::hypot(miss[0], miss[1]) <= 0.01*Speed(s.asked) + 2.5*big*FLT_EPSILON + 1e-4;
}
bool Passed(Step& s, void* p) {
    if (!There(s, p)) return false;
    History& h = *s.history; const double* off = s.pushed;
    double v[2] = {(double)s.target[0] + s.flow[0], (double)s.target[1] + s.flow[1]}, size = std::hypot(off[0], off[1]);
    if (size > 0) {
        double age = h.step ? h.clock - h.stepAt : 1, loss = (age < H ? age/H : 1)/H, back = -(v[0]*off[0] + v[1]*off[1])/size;
        if (size*loss > back) loss = back > 0 ? back/size : 0;     // it never pushes backwards
        for (int i = 0; i < 2; ++i) v[i] += off[i]*loss;
        h.step = true; h.stepAt = h.clock;
    }
    for (int i = 0; i < 2; ++i) Velocity(p)[i] = (float)v[i];
    h.location = Location(p);
    return true;
}
void __fastcall Restore(void* p) {
    Step* s = g_step;
    if (s && s->mode == Walk && !s->clean && Valid(*s, p) && Passed(*s, p)) return;
    if (s && s->blocked && !s->clean && (s->mode == Walk || s->mode == Fall) && Valid(*s, p)) {
        History& h = *s->history;
        if (s->mode == Walk) {
            // Between two touches the pawn picks up speed towards the wall. A stock tick starts without, so use what counted right after the last one.
            const double age = h.wall ? h.clock - h.wallAt : 1;
            Velocity(p) = Scrape(Velocity(p), s->initial, s->wanted, age < 1.5*H ? h.gain : s->gained, s->normal, age);
            h.wall = true; h.wallAt = h.clock; h.wallNormal = s->normal;
        } else if (!Slides(*s, p)) Velocity(p) = Unbounce(Velocity(p), s->wanted, s->normal);
        h.location = Location(p);
        return;
    }
    if (s && !s->clean && s->mode == Walk && Valid(*s, p)) { s->history->location = Location(p); return; }
    if (!s || !s->clean || !Valid(*s, p)) return;
    int axes = s->mode == Walk ? 2 : 3;
    // Walking can also adjust floor clearance in Z. Leave it alone. A wall
    // slide, step, lift or any other horizontal correction takes precedence.
    if (!Same(Location(p), s->end, axes)) { s->clean = false; return; }
    for (int i = 0; i < axes; ++i) Velocity(p)[i] = s->before[i];
    s->history->location = Location(p);
    if (axes == 2) s->error.xyz[2] = 0;
    s->history->error = s->error;
}

template<Physics& original, int mode>
void __fastcall Run(void* p, void* edx, float dt, int iterations) {
    Step* parent = g_step;
    bool reference = g_reference;
    g_reference = reference || dt == (float)H;
    Step step = {};
    g_step = nullptr;
    // For long hitches the engine subdivides the sweep. Don't mistake one
    // of those substeps for the entire move. Exact reference ticks stay stock.
    if (g_installed && GetCurrentThreadId() == g_thread && Mode(p) == mode && !Deleted(p) &&
        dt > 0 && dt <= 0.05f && !g_reference && !RootDriven(p)) {
        History& h = GetHistory(p);
        step.pawn = p;
        step.history = &h;
        step.mode = mode;
        step.player = &original == &oFall;
        step.dt = dt;
        step.initial = Velocity(p);
        step.start = Location(p);
        step.error = h.error;
        h.error = {};
        h.clock += dt;
        if constexpr (mode == Walk) {
            step.initial[2] = 0;
            step.requested = At<Vec>(p, 0x10C);
            step.boost = (At<unsigned>(p, 0x41C) & 0x4000) != 0;
            // The landing handler can dispatch walking immediately with the
            // unused portion of a falling step. Preserve that first fraction.
            step.boostTime = parent && parent->pawn == p && parent->mode == Fall && dt < parent->dt
                           ? H*dt/parent->dt : H;
            if (step.boost) {
                double prior = step.boostTime;
                if (stock_windows::landingTime) step.boostTime = stock_windows::landingTime(p, prior, dt);
                h.sideBoost = prior != step.boostTime;
            }
        }
        g_step = &step;
    }
    original(p, edx, dt, iterations);
    // The position-derived velocity is the last write in wall run and flying
    // (the physics mode of ladder moves). Both return directly afterwards.
    if constexpr (mode == Wall || mode == Fly) Restore(p);
    g_step = parent;
    g_reference = reference;
}

using Move = int(__fastcall*)(void*, void*, void*, Vec*, void*, unsigned, void*);
Move oMove = (Move)0xC12050;

// At low air speed both falling paths add (10-speed)/dt to the acceleration
// limit. Keep the initial limit for H, respecting requested input and the
// obstruction test. An interval crossing the end gets only the unused impulse.
double AirControl(double& left, double& limit, double speed, double base, double request, double dt) {
    if (base <= 0 || request <= 0) { left = 0; return base; }
    if (left <= 0 && speed < 10) {
        limit = base + (10-speed)/H;
        left = H;
    }
    if (left <= 0) return base;
    double t = left < dt ? left : dt;
    left -= t;
    return (std::fmin(limit, request)*t + std::fmin(base, request)*(dt-t))/dt;
}
void __fastcall LimitAir(void* p, float* args) {
    Step* s = g_step;
    if (!s || s->pawn != p || s->mode != Fall) return;
    History& h = *s->history;
    double speed = Speed(Velocity(p));
    if (speed >= 10 && h.airLeft <= 0) return;
    if (speed >= At<float>(p, 0x264) || !(args[1] > 0)) { h.airLeft = 0; return; }
    double base = At<float>(p, 0x274)*args[1];
    args[0] = (float)AirControl(h.airLeft, h.airLimit, speed, base, Speed(At<Vec>(p, 0x10C)), s->dt);
}
void *oAir, *oParentAir;
// ESI = pawn, XMM5 = unobstructed control, XMM6 = limit, XMM7 = dt.
__declspec(naked) void AirCommon() {
    __asm {
        sub esp, 16
        movss [esp], xmm6
        movss [esp + 4], xmm5
        movss [esp + 8], xmm7
        movss [esp + 12], xmm4
        mov edx, esp
        mov ecx, esi
        call LimitAir
        movss xmm6, [esp]
        movss xmm5, [esp + 4]
        movss xmm7, [esp + 8]
        movss xmm4, [esp + 12]
        add esp, 16
        ret
    }
}
__declspec(naked) void AirSite()       { __asm { call AirCommon } __asm { jmp [oAir] } }
__declspec(naked) void ParentAirSite() { __asm { call AirCommon } __asm { jmp [oParentAir] } }

// Only the primary MoveActor of each mode goes through here. All deflections
// and retry sweeps use the engine's untouched paths. FCheckResult.Time is +20h.
int __fastcall Sweep(void* world, void* edx, void* p, Vec* delta, void* rot, unsigned flags, void* hit) {
    Step* s = g_step;
    if (!s || !Valid(*s, p)) return oMove(world, edx, p, delta, rot, flags, hit);
    s->clean = false;
    const auto go = [&](Vec* d) { int moved = oMove(world, edx, p, d, rot, flags, hit); if (g_step == s) s->touch = At<float>(hit, 0x20) == 0; return moved; };
    if (s->attempted) { s->asks = false; return go(delta); }
    s->attempted = true;
    const bool asks = s->asks; s->asks = false;                       // an edge or a shortened step: not the way it wanted to go
    Vec start = Location(p), v = Velocity(p), move = *delta; const Vec native = v;
    if (!Same(start, s->history->location)) return go(delta);
    Vec speed = v;
    if (s->matched && Same(v, s->target) && s->mode == Walk) speed = s->travel;
    // An area that pushes (wind, the end of the roof slide in Escape) adds its speed to every fall tick, twice. So a tick gets its share of a stock one.
    const char* area = s->mode == Fall ? At<char*>(p, 0xE4) : nullptr;
    const Vec push = area ? At<Vec>(area, 0x1FC) : Vec{};
    if ((push[0] || push[1] || push[2]) && s->dt < H) {
        for (int i = 0; i < 3; ++i) if (move[i] != (push[i] + v[i])*s->dt) return go(delta);
        for (int i = 0; i < 3; ++i) { speed[i] = v[i] = (float)(v[i] + push[i]*(s->dt/H)); move[i] = speed[i]*s->dt; }
    }
    if (s->mode == Fall) s->history->slide.Tick(s->initial, v, s->dt);
    for (int i = 0; i < 3; ++i) {
        // Different delta e.g. edge avoidance or a shortened step.
        float expected = speed[i] * s->dt;
        if (move[i] != expected) return go(delta);
    }
    if (s->mode == Wall && s->matched && Same(v, s->target)) {
        for (int i = 0; i < 3; ++i) move[i] = s->travel[i] * s->dt;
        *delta = move; // wall contact uses the remaining fraction of this delta
    }
    Vec request = s->error.Request(move);
    Vec end;
    for (int i = 0; i < 3; ++i) end[i] = start[i] + request[i];
    s->asks = asks; s->asked = request;
    int moved = go(&request);
    if (At<float>(hit, 0x20) < 1) { s->blocked = true; s->time = At<float>(hit, 0x20); s->normal = At<Vec>(hit, 0x14); s->wanted = v; }
    if (moved && At<float>(hit, 0x20) == 1 && Valid(*s, p) && Same(Location(p), end) && Same(Velocity(p), native)) {
        s->error.Record(start, end, move);
        s->before = v;
        for (int i = 0; i < 2; ++i) s->before[i] += s->flow[i];
        s->end = end;
        s->clean = true;
    }
    return moved;
}

using Line = int(__fastcall*)(void*, void*, void*, void*, Vec*, Vec*, unsigned, Vec*, void*);
Line oLine = (Line)0xC14910;
struct Touch {                                                // what a line check fills in
    alignas(4) char at[0x4C] = {};
    Touch() { At<float>(at, 0x20) = 1; At<int>(at, 0x24) = At<int>(at, 0x40) = -1; }
    float time() const { return At<float>(at, 0x20); }
};
// Is the way free for the pawn's cylinder, moved by (x, y) from where it is?
bool Free(void* world, void* p, double x, double y) {
    void* cylinder = At<void*>(p, 0x170); if (!cylinder) return true;
    Vec from = Location(p), to, size = {{At<float>(cylinder, 0x1C0), At<float>(cylinder, 0x1C0), At<float>(cylinder, 0x1BC)}}; Touch t;
    for (int i = 0; i < 3; ++i) from[i] += At<float>(cylinder, 0x180 + 4*i);
    to = from; to[0] = (float)(to[0] + x); to[1] = (float)(to[1] + y);
    oLine(world, nullptr, t.at, p, &to, &from, 0x20DF, &size, nullptr);
    return t.time() == 1;
}
// Step-up and slide (012B7860): up by the step height and 0.1 unit back from the obstacle, over, down. The push back belongs to a stock tick, a
// shorter tick gets its share: the rest is given back in the move forward, if nothing is there up to 0.1 unit further. In front of a wall the pawn
// keeps its distance as in the original. Closer than that, rounding puts it inside the wall, and a tick that moves less than 0.1 unit feels nothing.
int __fastcall StepUp(void* world, void* edx, void* p, Vec* delta, void* rot, unsigned flags, void* hit) {
    Step* s = g_step;
    if (!s || s->mode != Walk || !Valid(*s, p)) return oMove(world, edx, p, delta, rot, flags, hit);
    Vec was = Location(p), off = {{(*delta)[0], (*delta)[1], 0}};
    s->out = off;
    Vec from = was, lift = *delta;
    if (s->dt < H && s->touch && (off[0] || off[1])) {
        // Exactly at a face the game takes the pawn for stuck in it and puts it 1 unit out and 1 up (C12050). So back first, then straight up.
        oMove(world, edx, p, &off, rot, flags, hit);
        for (int i = 0; i < 3; ++i) lift[i] -= Location(p)[i] - was[i];
        was = Location(p);
    }
    int moved = oMove(world, edx, p, &lift, rot, flags, hit);
    if (s->dt < H && (off[0] || off[1]) && At<float>(hit, 0x20) == 0 && Valid(*s, p)) {
        // Rounding put the pawn just inside the face, where it cannot be lifted. Move out and lift again.
        oMove(world, edx, p, &off, rot, flags, hit);
        for (int i = 0; i < 2; ++i) s->start[i] += Location(p)[i] - was[i];
        Vec rest = *delta; rest[2] -= Location(p)[2] - was[2];                     // the first try may have moved it up a little
        from = Location(p);
        moved = oMove(world, edx, p, &rest, rot, flags, hit);
    }
    for (int i = 0; i < 2; ++i) s->push[i] = (double)Location(p)[i] - from[i], s->pushed[i] += s->push[i];
    return moved;
}
int __fastcall StepForward(void* world, void* edx, void* p, Vec* delta, void* rot, unsigned flags, void* hit) {
    Step* s = g_step;
    if (!s || s->mode != Walk || !Valid(*s, p)) return oMove(world, edx, p, delta, rot, flags, hit);
    Vec want = *delta; double rest = 1 - Share(*s), ahead[2];
    for (int i = 0; i < 2; ++i) { want[i] = (float)(want[i] - s->push[i]*rest); ahead[i] = want[i] - s->push[i]; s->push[i] = 0; }
    const bool back = rest > 0 && (ahead[0] != want[0] || ahead[1] != want[1]), free = !back || Free(world, p, ahead[0], ahead[1]);
    int moved = oMove(world, edx, p, back && free ? &want : delta, rot, flags, hit);
    s->lifted = true; s->stuck |= !free || At<float>(hit, 0x20) < 1;
    return moved;
}
// Bevelled edges, pipes and low steep lips: a stock tick covers about 10 units and comes down behind them. A short tick always comes down on
// them, finds the floor too steep and is put back, so the pawn would stop dead. Judge the floor where a stock tick would come down.
bool TooSteep(void* p, void* hit) { return At<float>(hit, 0x20) < 1 && At<float>(hit, 0x1C) < At<float>(p, 0x1C8); }
// Looks ahead for the rest of a stock tick, at the pawn's height, and down from there. z: the height to come down at.
bool Ahead(void* world, void* p, unsigned flags, Vec* extent, double& z) {
    double left = H - g_step->dt; if (left <= 0) return false;
    Vec from = Location(p), over = from, down;
    for (int i = 0; i < 2; ++i) over[i] = (float)(from[i] + Velocity(p)[i]*left);
    Touch wall, floor;
    oLine(world, nullptr, wall.at, p, &over, &from, flags, extent, nullptr);
    if (wall.time() < 1) return false;
    double depth = At<float>(p, 0x1C0) + 2; down = over; down[2] = (float)(down[2] - depth);
    oLine(world, nullptr, floor.at, p, &down, &over, flags, extent, nullptr);
    if (floor.time() >= 1 || TooSteep(p, floor.at)) return false;
    z = over[2] - floor.time()*depth;
    return true;
}
bool Walking(void* p) { Step* s = g_step; return s && s->mode == Walk && s->dt < H && Valid(*s, p); }
// The floor under the step that was just made
int __fastcall StepFloor(void* world, void* edx, void* hit, void* p, Vec* end, Vec* start, unsigned flags, Vec* extent, void* source) {
    int r = oLine(world, edx, hit, p, end, start, flags, extent, source);
    double z; Step* s = g_step;
    if (!Walking(p) || !TooSteep(p, hit) || !There(*s, p) || !Ahead(world, p, flags, extent, z)) return r;
    s->hold = true; s->holdZ = z; s->history->bridge = H - s->dt; At<float>(hit, 0x20) = 1;
    return 1;
}
int __fastcall StepDown(void* world, void* edx, void* p, Vec* delta, void* rot, unsigned flags, void* hit) {
    Vec d = *delta;
    if (Walking(p) && g_step->hold) d[2] = (float)(g_step->holdZ - Location(p)[2]);
    int moved = oMove(world, edx, p, &d, rot, flags, hit);
    if (Walking(p) && g_step->lifted && g_step->stuck && At<float>(hit, 0x20) == 0 && (g_step->out[0] || g_step->out[1])) {
        // It touches the wall so closely that it cannot get down again, and the next tick would lift it once more. Move out first.
        Vec was = Location(p); oMove(world, edx, p, &g_step->out, rot, flags, hit);
        if (Walking(p)) for (int i = 0; i < 2; ++i) g_step->start[i] += Location(p)[i] - was[i];
        moved = oMove(world, edx, p, &d, rot, flags, hit);
    }
    return moved;
}
// The floor under the pawn at the end of the tick. While it crosses such an edge, it stays at its height for at most the rest of a stock tick.
int __fastcall WalkFloor(void* world, void* edx, void* hit, void* p, Vec* end, Vec* start, unsigned flags, Vec* extent, void* source) {
    int r = oLine(world, edx, hit, p, end, start, flags, extent, source);
    if (!Walking(p)) return r;
    Step* s = g_step; History& h = *s->history; double z;
    if (At<float>(hit, 0x20) == 0 && (s->blocked || (h.wall && h.clock - h.wallAt < 2*H))) {
        // Touching a wall exactly, the pawn cannot be moved at all, and the floor seems to be right under it. The game would lift it by 2 units.
        Vec n = s->blocked ? s->normal : h.wallNormal, a = *start, b = *end;
        if (Steep(n)) {
            for (int i = 0; i < 2; ++i) { a[i] = (float)(a[i] + 0.1*n[i]); b[i] = (float)(b[i] + 0.1*n[i]); }
            Touch floor; int again = oLine(world, nullptr, floor.at, p, &b, &a, flags, extent, source);
            if (floor.time() > 0) { memcpy(hit, floor.at, sizeof floor.at); r = again; }
        }
    }
    if (!TooSteep(p, hit)) { if (h.bridge > 0 && At<float>(hit, 0x20) < 1) h.bridge = 0; }
    else if (h.bridge <= 0 && !s->hold && Ahead(world, p, flags, extent, z)) h.bridge = H;
    if (h.bridge <= 0) return r;
    h.bridge -= s->dt;
    if (h.bridge <= 0 && !s->hold) return r;
    At<Vec>(hit, 0x14) = {{0, 0, 1}}; At<float>(hit, 0x20) = 2.15f/(At<float>(p, 0x1C0) + 2);      // the usual clearance over a flat floor
    if (!At<void*>(hit, 4)) At<void*>(hit, 4) = At<void*>(p, 0x74);
    return 0;
}
// The floor under the pawn is too steep to stand on: 012BFE1E moves it back down, about 3 units however short the tick is. That is a wall, not speed.
int __fastcall SteepSlide(void* world, void* edx, void* p, Vec* delta, void* rot, unsigned flags, void* hit) {
    if (Walking(p)) { Step* s = g_step; s->wanted = Velocity(p); s->normal = At<Vec>(p, 0x2A0); s->blocked = true; s->clean = s->asks = false; }
    return oMove(world, edx, p, delta, rot, flags, hit);
}

// After a step the body and the view start at the old height and ease to the new one (012BA2E0): 10 parts per second of what is left, but at least
// 1 unit per tick. At 600 Hz that is over in 40 ms instead of 226, a jolt. Make both parts depend on time.
using Smoothing = void(__fastcall*)(void*, void*, float);
Smoothing oSmooth;
void __fastcall SmoothStep(void* p, void* edx, float dt) {
    void* part[2] = {At<void*>(p, 0x5D8), At<void*>(p, 0x5DC)}; float was[2] = {};
    for (int i = 0; i < 2; ++i) if (part[i]) was[i] = At<float>(part[i], 0x188);
    oSmooth(p, edx, dt);
    if (dt == (float)H || !(dt > 0)) return;
    for (int i = 0; i < 2; ++i) {
        if (!part[i] || part[i] != At<void*>(p, i ? 0x5DC : 0x5D8)) continue;
        double left = (double)At<float>(p, 0x5D4) - was[i], size = std::abs(left);
        if (size <= 0.0001) continue;
        double step = std::fmax(size*(1 - std::pow(1 - 10*H, dt/H)), dt/H);
        At<float>(part[i], 0x188) = (float)(was[i] + std::copysign(std::fmin(step, size), left));
    }
}

// The separate low-friction slope sweep adds a*dt^2 to Location. The walk
// tail then divides total displacement by dt, so this is also an acceleration.
// Use a*dt*(dt+H)/2 for travel and a*dt for the velocity increment. Replacing
// just dt^2 with dt*H would add a*H to velocity on every rendered frame.
int __fastcall SlopeSweep(void* world, void* edx, void* p, Vec* delta, void* rot, unsigned flags, void* hit) {
    Step* s = g_step;
    if (!s || s->mode != Walk || !Valid(*s, p) || (s->attempted && !s->clean))
        return oMove(world, edx, p, delta, rot, flags, hit);
    Vec from = Location(p);
    if (!s->attempted) {
        if (Speed(Velocity(p)) != 0 || !Same(from, s->history->location, 2))
            return oMove(world, edx, p, delta, rot, flags, hit);
        s->before = Velocity(p);
    } else if (!Same(from, s->end, 2)) {
        s->clean = false;
        return oMove(world, edx, p, delta, rot, flags, hit);
    }
    s->clean = false;
    Vec d;
    for (int i = 0; i < 3; ++i) d[i] = (float)((*delta)[i] * (0.5 + 0.5*H/s->dt));
    Vec request = s->error.Request(d), end;
    for (int i = 0; i < 3; ++i) end[i] = from[i] + request[i];
    int moved = oMove(world, edx, p, &request, rot, flags, hit);
    if (moved && At<float>(hit, 0x20) == 1 && Valid(*s, p) && Same(Location(p), end)) {
        s->error.Record(from, end, d);
        for (int i = 0; i < 2; ++i) s->before[i] += (*delta)[i]/s->dt;
        s->end = end;
        s->clean = true;
    }
    return moved;
}

// The edge test builds forward and diagonal probes from the move delta.
// Its other output is a world-space edge location and must stay unscaled.
using Edge = Vec*(__fastcall*)(void*, void*, Vec*, Vec, Vec*);
Edge oEdge = (Edge)0x12B8A30;
Vec* __fastcall EdgeProbe(void* p, void* edx, Vec* out, Vec delta, Vec* edge) {
    Step* s = g_step;
    if (!s || s->mode != Walk || !Valid(*s, p)) return oEdge(p, edx, out, delta, edge);
    double scale = H / s->dt;
    Vec probe;
    for (int i = 0; i < 3; ++i) probe[i] = (float)(delta[i] * scale);
    Vec* r = oEdge(p, edx, out, probe, edge);
    // The caller tests equality to detect a deflection. Avoid even a one-ulp
    // difference on an unobstructed probe.
    if (Same(*r, probe)) *r = delta;
    else for (int i = 0; i < 3; ++i) (*r)[i] = (float)((*r)[i] / scale);
    return r;
}

// Coil used to spend a full step even if less than one step remained. Keep
// HeightBoostLeft in nominal units and spend it over the stock duration.
void CoilBudget(float total, float duration, float& left, float& delta) {
    if (!(total > 0 && duration > 0 && left > 0 && delta > 0)) return;
    double scale = std::ceil(duration/H)*H / duration;
    if (delta >= left*scale) { delta = (float)(left*scale); left = 0; }
    else left = (float)(left - delta/scale);
}
thread_local bool g_coil;
void __fastcall BoundCoil(void* move, float* args) {
    g_coil = g_installed && args[2] > 0 && args[2] != (float)H;
    if (g_coil) {
        CoilBudget(At<float>(move, 0x190), At<float>(move, 0x18C), args[1], args[0]);
        args[1] += args[0]; // stock subtracts the actual sweep at 0120BFBA
    }
}
void* oCoil;
// ESI = TdMove_Coil. XMM1 = proposed boost, XMM2 = remaining height.
__declspec(naked) void CoilSite() {
    __asm {
        mov ecx, esi
        mov eax, [esp + 60h]
        push eax
        sub esp, 8
        movss [esp], xmm1
        movss [esp + 4], xmm2
        mov edx, esp
        call BoundCoil
        xorps xmm0, xmm0
        movss xmm1, [esp]
        movss xmm2, [esp + 4]
        add esp, 12
        jmp [oCoil]
    }
}
// The separate vertical sweep precedes falling in the same tick. Keep a
// single position remainder across both, including at large world coordinates.
int __fastcall CoilSweep(void* world, void* edx, void* p, Vec* delta, void* rot, unsigned flags, void* hit) {
    if (!g_coil || g_thread != GetCurrentThreadId() || Mode(p) != Fall || Teleported(p) || Deleted(p))
        return oMove(world, edx, p, delta, rot, flags, hit);
    History& h = GetHistory(p);
    Vec from = Location(p), request = *delta;
    request[2] = (float)(request[2] + h.error.xyz[2]);
    int moved = oMove(world, edx, p, &request, rot, flags, hit);
    if (h.pawn != p) return moved;
    if (moved && At<float>(hit, 0x20) == 1 && !Deleted(p) && !Teleported(p) &&
        Same(from, Location(p), 2) && Location(p)[2] == from[2] + request[2]) {
        h.error.xyz[2] += (*delta)[2] - ((double)Location(p)[2] - from[2]);
        h.location = Location(p);
    } else h.error = {};
    return moved;
}

// +414/+418 take a hidden FVector* result, then forward, strafe, yaw, dt.
// Keep the original's energy update, weapon selection and rounding. Only
// associate its result with CalcVelocity when script passed it through intact.
using Accel = Vec*(__fastcall*)(void*, void*, Vec*, float, float, int, float);
Accel oWalkInput, oSprintInput;
void* g_controller;
int g_input, g_yaw, g_size, g_radius, g_height;
void Ready() {
    void* c = ub::FindObject("Class", "TdGame.TdPlayerController");
    g_input = ub::FieldOffset(c, "PlayerInput");
    g_yaw = ub::FieldOffset(ub::FindObject("Class", "Engine.PlayerInput"), "aTurn");
    g_size = ub::FieldOffset(c, "InputSize");
    g_radius = ub::FieldOffset(c, "InputMaxSprintRaduisLimit");
    g_height = ub::FieldOffset(c, "InputMaxSprintHeightLimit");
    if (g_input >= 0 && g_yaw >= 0 && g_size >= 0 && g_radius >= 0 && g_height >= 0) g_controller = c;
    else ub::Log("PawnPhysics: no controller metadata, skipping turn and sprint launch adjustments");
}
int ReferenceTurn(float yaw, int passed, double dt) {
    // Only recover the dropped fraction when the controller supplied this int.
    if (!(dt > 0) || dt == (float)H || std::trunc(yaw) != (double)passed) return passed;
    double turn = yaw * H / dt;
    return std::abs(turn) < INT_MAX ? (int)turn : passed;
}
template<bool sprint>
Vec* __fastcall InputHook(void* p, void* edx, Vec* out, float fwd, float side, int turn, float dt) {
    Accel original = sprint ? oSprintInput : oWalkInput;
    if (!g_installed || g_thread != GetCurrentThreadId() || Deleted(p))
        return original(p, edx, out, fwd, side, turn, dt);
    bool launch = false;
    void* c = At<void*>(p, 0x1CC);
    if (c && g_controller && ub::IsA(c, g_controller)) {
        void* input = At<void*>(c, g_input);
        if constexpr (sprint) if (input) turn = ReferenceTurn(At<float>(input, g_yaw), turn, dt);
        launch = !sprint && fwd > At<float>(c, g_height) && At<float>(c, g_size) > At<float>(c, g_radius)
                 && Speed(Velocity(p)) == 0;
    }
    Vec* r = original(p, edx, out, fwd, side, turn, dt);
    if (Mode(p) == Walk && !Deleted(p))
        GetHistory(p).input = {g_tick, sprint, launch, *r, fwd, side, turn};
    return r;
}

// The engine builds evenly spaced linear acceleration points at initialization.
// Use the actual weapon curve, falling back to the measured acceleration on
// custom curves. No curve scan on the movement path.
struct Point { float speed, accel, arrive, leave; uint8_t mode; };
static_assert(sizeof(Point) == 20);
struct Curve { Point* points; int count; };
struct Segment { double accel, slope, end; };
Segment Sample(Curve c, double v) {
    if (!c.points || c.count < 2 || c.count > 64 || !(v >= 0)) return {};
    double last = c.points[c.count - 1].speed;
    if (!(last > v)) return {};
    int i = (int)(v * (c.count - 1) / last);
    if (i >= c.count - 1) return {};
    Point a = c.points[i], b = c.points[i+1];
    if (a.mode || a.speed > v || !(b.speed > v)) return {};
    double slope = (b.accel - a.accel) / (b.speed - a.speed);
    return {a.accel + slope*(v - a.speed), slope, b.speed};
}

// Split a straight sprint at a curve knot. Starting with the native acceleration
// retains its 0.1-unit rounding and any signed difference in floor friction.
Motion Sprint(Curve c, double v, double accel, double drag, double dt) {
    Segment seg = Sample(c, v);
    double m = seg.slope - drag;
    Motion r = Advance(v, accel, m, dt);
    if (seg.end > v && r.speed > seg.end && accel > 0 && 1 + m*H > 0) {
        double t = std::abs(m) < 1e-7 ? (seg.end-v)/accel :
                   H*std::log1p(m*(seg.end-v)/accel)/std::log1p(m*H);
        if (t > 0 && t < dt) {
            Motion first = Advance(v, accel, m, t);
            Segment next = Sample(c, seg.end);
            Motion rest = Advance(seg.end, accel + m*(seg.end-v), next.slope - drag, dt-t);
            return {rest.speed, first.distance + rest.distance};
        }
    }
    return r;
}

void SetAxis(Step& s, int i, Motion motion) {
    s.target[i] = (float)motion.speed;
    s.travel[i] = (float)(motion.distance / s.dt);
}
void Drive(Step& s, Vec acc, float friction) {
    History& h = *s.history;
    Input in = h.input;
    if (in.tick != g_tick || !Same(in.acceleration, acc, 2)) { h.launchLeft = 0; return; }
    void* p = s.pawn;
    double dt = s.dt, speed = Speed(s.initial);
    void* weapon = At<void*>(p, 0x8F4);
    Curve curve = At<Curve>(p, weapon && At<uint8_t>(weapon, 0x460) == 1 ? 0x6E4 : 0x6D4);
    // The first forward input from rest always goes through walk acceleration.
    // The next input can already request sprint, even a fraction of H later.
    if (!in.sprint) h.launchLeft = in.startsSprint && in.strafe == 0 ? H : 0;
    if (h.launchLeft > 0 && in.forward > 0 && in.strafe == 0 && !in.turn) {
        double k = At<float>(p, 0x6C0), base = At<float>(p, 0x6B4), minSpeed = At<float>(p, 0x6B8);
        double goal = minSpeed + in.forward*(base - minSpeed);
        double t = dt < h.launchLeft ? dt : h.launchLeft;
        double a = speed == 0 ? Speed(acc) : k*(goal-speed);
        Motion r = Advance(speed, a, -k, t);
        h.launchLeft -= t;
        if (dt > t) {
            Motion rest = Sprint(curve, r.speed, Sample(curve, r.speed).accel, 0, dt-t);
            r = {rest.speed, r.distance + rest.distance};
        }
        Vec dir = speed == 0 ? acc : s.initial;
        double len = Speed(dir);
        if (len == 0) return;
        for (int i = 0; i < 2; ++i) SetAxis(s, i, {dir[i]*r.speed/len, dir[i]*r.distance/len});
    } else {
        h.launchLeft = 0;
        // Resolve the engine's net acceleration into the pawn's own axes.
        // Walking has independent forward and strafe gains. In a sprint the
        // tangential error relaxes toward the new heading at the steering gain.
        double yaw = (At<int>(p, 0xF8) & 0xFFFC) * (6.283185307179586 / 65536);
        double x = std::cos(yaw), y = std::sin(yaw);
        if (in.sprint && speed > 0) { x = s.initial[0]/speed; y = s.initial[1]/speed; }
        double vx = s.initial[0], vy = s.initial[1];
        double ax = acc[0] - 0.1*friction*vx, ay = acc[1] - 0.1*friction*vy;
        s.gained = {{(float)(ax*H), (float)(ay*H), 0}};
        double u = vx*x + vy*y, w = vy*x - vx*y;
        double a = ax*x + ay*y, b = ay*x - ax*y;
        double drag = At<float>(p, 0x6D0) * std::abs((double)in.turn) / 32768;
        Motion f = in.sprint ? Sprint(curve, speed, a, drag, dt) : Advance(u, a, -At<float>(p, 0x6C0), dt);
        Motion side = Advance(w, b, -At<float>(p, in.sprint ? 0x6C4 : 0x6BC), dt);
        SetAxis(s, 0, {x*f.speed - y*side.speed, x*f.distance - y*side.distance});
        SetAxis(s, 1, {y*f.speed + x*side.speed, y*f.distance + x*side.distance});
    }
    s.matched = true;
}

void __fastcall Braking(void* p) {
    if (g_step && g_step->pawn == p && g_step->mode == Walk) g_step->brake = true;
}

// CalcVelocity has already applied the movement's acceleration limit and
// chosen between root motion, precise motion, braking and ordinary movement.
// This site immediately precedes its original max-speed clamp and RMVelocity.
void __fastcall Integrate(void* p, void* stack) {
    Step* step = g_step;
    if (!step || step->pawn != p || (step->mode != Walk && step->mode != Wall) || step->dt != At<float>(stack, 0x50) ||
        At<int>(stack, 0x5C) || At<int>(stack, 0x64) || Deleted(p)) return;
    Step& s = *step;
    History& h = *s.history;
    // A precise-location move explicitly skips both drag and braking.
    void** moves = At<void**>(p, 0x5FC);
    void* active = moves ? moves[At<uint8_t>(p, 0x4FE)] : nullptr;
    if (active && (At<unsigned>(active, 0x4C) & 0x4000)) return;
    Vec acc = At<Vec>(p, 0x10C);
    float friction = At<float>(stack, 0x58);
    s.target = s.travel = Velocity(p);
    for (int i = 0; i < 2; ++i) s.gained[i] = (float)((s.target[i] - s.initial[i])*(H/s.dt));
    if (s.mode == Wall) {
        for (int i = 0; i < 3; ++i) {
            double m = i < 2 ? -friction : 0;
            SetAxis(s, i, Advance(s.initial[i], acc[i] + m*s.initial[i], m, s.dt));
        }
        s.matched = true;
    } else if (s.brake) {
        h.boostLeft = h.launchLeft = 0;
        double v = Speed(s.initial);
        if (v == 0) return;
        Motion r = Brake(v, friction, At<float>(p, 0x710), s.dt);
        for (int i = 0; i < 2; ++i) SetAxis(s, i, {s.initial[i]*r.speed/v, s.initial[i]*r.distance/v});
        s.matched = true;
    } else if (s.boost || h.boostLeft > 0) {
        // LandNormal sets bForceMaxAccelOneFrame. Stock consumes the bit and
        // picks the acceleration (including mobility) before arriving here.
        if (s.boost) { h.boostLeft = s.boostTime; h.boost = acc; }
        // Honor new input immediately during the remainder of a boost.
        Vec force = h.boost;
        // After a turning dodge the steering correction can be almost
        // perpendicular to the unchanged forward input. That correction
        // is not the direction of the remaining forward landing impulse.
        bool steady = h.sideBoost && h.input.tick == g_tick && h.input.forward >= .99f &&
                      h.input.strafe == 0 && !h.input.turn;
        if (!s.boost && !steady && Speed(acc) > 0) {
            double scale = Speed(force)/Speed(acc);
            for (int i = 0; i < 2; ++i) force[i] = (float)(acc[i]*scale);
        }
        double t = h.boostLeft < s.dt ? h.boostLeft : s.dt;
        h.boostLeft -= t;
        for (int i = 0; i < 2; ++i) {
            double m = -0.1*friction;
            Motion r = Advance(s.initial[i], force[i] + m*s.initial[i], m, t);
            if (s.dt > t) {
                Motion rest = Advance(r.speed, s.requested[i] + m*r.speed, m, s.dt-t);
                r = {rest.speed, r.distance + rest.distance};
            }
            SetAxis(s, i, r);
        }
        s.matched = true;
    } else Drive(s, acc, friction);
    if (s.matched) Velocity(p) = s.target;
    if (s.mode == Walk && h.wall && h.clock - h.wallAt < 1.5*s.dt) h.gain = s.gained;
}

// Feed the mean speed to the sweep builder. Leave instantaneous velocity on
// the pawn. A stock speed cap or bot override wins. As with the slope term,
// the volume contribution of 25*dt*current is fed back into velocity.
void __fastcall WalkSpeed(void* p, float* speed) {
    Step* s = g_step;
    if (!s || s->pawn != p || s->attempted || s->mode != Walk || Deleted(p)) return;
    Vec v = Velocity(p);
    void* volume = At<void*>(p, 0xE4);
    Vec current = volume ? At<Vec>(volume, 0x1FC) : Vec{};
    for (int i = 0; i < 2; ++i) {
        if (speed[i] != v[i] + current[i]*25*s->dt) return;
    }
    if (!s->matched || !Same(s->target, v)) s->travel = v;
    s->matched = true;
    s->target = v;
    for (int i = 0; i < 2; ++i) {
        s->flow[i] = current[i]*25*s->dt;
        s->travel[i] += (float)(current[i]*25*(s->dt+H)*0.5);
        speed[i] = s->travel[i];
        s->asked[i] = s->travel[i]*s->dt;
    }
    s->asks = true;
}


// All the following mid-function sites have ESI = pawn, empty x87 stack
// and no live flags. Each trampoline replays whole instructions.
void *oBrake, *oIntegrate, *oSpeed, *oWalkEnd, *oFallEnd, *oParentEnd, *oClimbEnd;
__declspec(naked) void BrakeSite() {
    __asm {
        mov ecx, esi
        call Braking
        movss xmm4, [esp + 58h]     // friction
        xorps xmm7, xmm7
        jmp [oBrake]
    }
}
__declspec(naked) void IntegrateSite() {
    __asm {
        mov edx, esp
        mov ecx, esi
        call Integrate
        xorps xmm7, xmm7
        jmp [oIntegrate]
    }
}
__declspec(naked) void SpeedSite() {
    __asm {
        lea edx, [esp + 154h]
        mov ecx, esi
        push eax
        movss [esp], xmm3          // remaining time
        call WalkSpeed
        movss xmm3, [esp]
        pop eax
        movss xmm2, [esp + 158h]   // Y was already loaded
        xorps xmm0, xmm0
        jmp [oSpeed]
    }
}
__declspec(naked) void WalkEnd() {
    __asm {
        mov ecx, esi
        call Restore
        jmp [oWalkEnd]
    }
}
// After reconstruction, before the original conditional 2*v - vOld. Preserve
// the saved old Z in XMM4 and the zero operand in XMM2 for wall climbing.
__declspec(naked) void RestoreAir() {
    __asm {
        push eax
        movss [esp], xmm4
        mov ecx, esi
        call Restore
        movss xmm4, [esp]
        pop eax
        xorps xmm2, xmm2
        ret
    }
}
__declspec(naked) void FallEnd()   { __asm { call RestoreAir } __asm { jmp [oFallEnd] } }
__declspec(naked) void ParentEnd() { __asm { call RestoreAir } __asm { jmp [oParentEnd] } }
__declspec(naked) void ClimbEnd()  { __asm { call RestoreAir } __asm { jmp [oClimbEnd] } }

bool Early() {
    bool ok = ub::HookFn(0x12BEF70, (void*)Run<oWalk, Walk>, (void**)&oWalk,
        "\x81\xEC\xC4\x01\x00\x00", 6, "TdPawn walk");
    ok &= ub::HookFn(0x12C0980, (void*)Run<oFall, Fall>, (void**)&oFall,
        "\x6A\xFF\x68\xAB\x72\x9E\x01", 7, "TdPlayerPawn fall");
    ok &= ub::HookFn(0xF07B30, (void*)Run<oParentFall, Fall>, (void**)&oParentFall,
        "\x81\xEC\xD8\x01\x00\x00", 6, "Pawn fall");
    ok &= ub::HookFn(0x12BBA30, (void*)Run<oWall, Wall>, (void**)&oWall,
        "\x81\xEC\xD8\x01\x00\x00", 6, "TdPawn wall run");
    ok &= ub::HookFn(0x12BCC00, (void*)Run<oClimb, Climb>, (void**)&oClimb,
        "\x81\xEC\x5C\x01\x00\x00", 6, "TdPawn wall climb");
    ok &= ub::HookFn(0xF00C30, (void*)Run<oFly, Fly>, (void**)&oFly,
        "\x0F\x57\xDB\xF3\x0F\x10\x25\x18\x93\xA9\x01", 11, "Pawn flying");
    ok &= ub::PatchCall(0x12BF90C, 0xC12050, (void*)Sweep, "walk sweep");
    ok &= ub::PatchCall(0x12B7A35, 0xC12050, (void*)StepUp, "step up sweep");
    ok &= ub::PatchCall(0x12B7A7E, 0xC12050, (void*)StepForward, "step forward sweep");
    ok &= ub::PatchCall(0x12B7BF3, 0xC14910, (void*)StepFloor, "floor under a step");
    ok &= ub::PatchCall(0x12B8A12, 0xC12050, (void*)StepDown, "step down sweep");
    ok &= ub::PatchCall(0x12BFC5E, 0xC14910, (void*)WalkFloor, "walk floor");
    ok &= ub::PatchCall(0x12BFE1E, 0xC12050, (void*)SteepSlide, "steep floor sweep");
    ok &= ub::HookFn(0x12BA2E0, (void*)SmoothStep, (void**)&oSmooth, "\x51\x8A\x81\xFE\x04\x00\x00", 7, "step smoothing");
    ok &= ub::PatchCall(0x12C02D1, 0xC12050, (void*)SlopeSweep, "slope sweep");
    ok &= ub::PatchCall(0x12C15CA, 0xC12050, (void*)Sweep, "player fall sweep");
    ok &= ub::PatchCall(0xF08787, 0xC12050, (void*)Sweep, "pawn fall sweep");
    ok &= ub::PatchCall(0x12BBEDD, 0xC12050, (void*)Sweep, "wall run sweep");
    ok &= ub::PatchCall(0x12BD091, 0xC12050, (void*)Sweep, "wall climb sweep");
    ok &= ub::PatchCall(0xF00F3E, 0xC12050, (void*)Sweep, "ladder and flying sweep");
    ok &= ub::PatchCall(0x12BE159, 0x12B8A30, (void*)EdgeProbe, "edge anticipation");
    ok &= ub::HookFn(0x120BFAD, (void*)CoilSite, &oCoil, "\x33\xC0\x83\xC9\xFF", 5, "coil height");
    ok &= ub::PatchCall(0x120C04E, 0xC12050, (void*)CoilSweep, "coil sweep");
    ok &= ub::HookFn(0x12C0950, (void*)WalkEnd, &oWalkEnd, "\x8B\x8E\xCC\x01\x00\x00", 6, "walk feedback");
    static const char compareZ[] = "\x0F\x2F\xA6\x08\x01\x00\x00";
    ok &= ub::HookFn(0x12C25FF, (void*)FallEnd, &oFallEnd, compareZ, 7, "player fall feedback");
    ok &= ub::HookFn(0xF08D33, (void*)ParentEnd, &oParentEnd, compareZ, 7, "pawn fall feedback");
    ok &= ub::HookFn(0x12BD6D6, (void*)ClimbEnd, &oClimbEnd, compareZ, 7, "wall climb feedback");
    static const char loadAccel[] = "\xF3\x0F\x10\x96\x0C\x01\x00\x00";
    ok &= ub::HookFn(0x12C0FA6, (void*)AirSite, &oAir, loadAccel, 8, "player air start");
    ok &= ub::HookFn(0xF0810F, (void*)ParentAirSite, &oParentAir, loadAccel, 8, "pawn air start");
    ok &= ub::HookFn(0x12B57F0, (void*)InputHook<false>, (void**)&oWalkInput,
        "\x55\x8B\xEC\x83\xE4\xF0", 6, "walk input");
    ok &= ub::HookFn(0x12BD920, (void*)InputHook<true>, (void**)&oSprintInput,
        "\x55\x8B\xEC\x83\xE4\xF0", 6, "sprint input");
    ok &= ub::HookFn(0x12B3685, (void*)BrakeSite, &oBrake,
        "\x8B\x96\x00\x01\x00\x00", 6, "braking branch");
    ok &= ub::HookFn(0x12B3C96, (void*)IntegrateSite, &oIntegrate,
        "\xF3\x0F\x10\x96\x00\x01\x00\x00", 8, "TdPawn pre-cap velocity");
    ok &= ub::HookFn(0x12BF6B9, (void*)SpeedSite, &oSpeed,
        "\x83\xBC\x24\xDC\x01\x00\x00\x08", 8, "walk displacement");
    if (!ok) return false;
    // The component test is a displacement test, not a speed limit. Retain
    // the exact-zero fast path but let tiny nonzero requests reach Sweep.
    static const float tiny = FLT_MIN;
    const float* cutoff = &tiny;
    ok &= ub::PatchBytes(0x12BF6C3, &cutoff, "\xC0\xD1\xAC\x01", 4, "small walk displacement");

    // Both dispatchers drop a rest of time below 0.0003 s, 1.9 % of a stock tick. Above 3300 FPS that would be whole ticks, so let it be 1.9 % of
    // the current one. Without any limit, a rest from rounding becomes a tick of its own, and distance / time turns the player around at an edge.
    const float* least = &g_least;
    ok &= ub::PatchBytes(0x12B0964, &least, "\xCC\x49\xAE\x01", 4, "TdPawn shortest step");
    ok &= ub::PatchBytes(0xF064B4, &least, "\xCC\x49\xAE\x01", 4, "Pawn shortest step");
    g_installed = ok;
    return ok;
}
} // namespace
UB_MODULE(pawn_physics, "PawnPhysics", Early, Ready, PreTick, nullptr);

