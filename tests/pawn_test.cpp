// Offline x86 tests. Exercise the physics wrappers with a float-position
// stand-in for MoveActor. Native 62 Hz recurrences are evaluated independently.
#include "../src/rate/pawn_physics.cpp"
#include "../src/rate/pawn_moves.cpp"
#include <cstdio>
#include <initializer_list>
#include <cstring>
namespace ub {
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { return true; }
bool PatchBytes(uintptr_t, const void*, const void*, size_t, const char*) { return true; }
void Log(const char*, ...) {}
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool IsA(const void*, const void*) { return false; }
ModuleReg::ModuleReg(Module*) {}
}

namespace {
int fails, checks;
void Check(const char* name, int hz, double got, double want, double tol) {
    ++checks;
    if (!(std::abs(got - want) <= tol)) {
        ++fails;
        printf("FAIL %s %d Hz: %.8f expected %.8f (+/- %.6f)\n", name, hz, got, want, tol);
    }
}
struct Pawn {
    alignas(16) unsigned char bytes[0x900];
    explicit Pawn(int mode) : bytes{} {
        At<unsigned>(this, 4) = ++next;
        At<uint8_t>(this, 0x68) = (uint8_t)mode;
        At<float>(this, 0x710) = 0.5f;
        At<float>(this, 0x6B4) = 400;
        At<float>(this, 0x6B8) = 10;
        At<float>(this, 0x6C0) = 7;
        At<float>(this, 0x6BC) = 10;
        At<float>(this, 0x6C4) = 30;
        Location(this) = {{50000, -50000, 50000}};
    }
    static unsigned next;
};
unsigned Pawn::next;

bool blocked, deflect, teleport;
double curb, every; int steps;
int __fastcall FakeMove(void*, void*, void* p, Vec* d, void*, unsigned, void* hit) {
    float t = blocked ? 0.25f : 1;
    At<float>(hit, 0x20) = t;
    if (blocked) At<Vec>(hit, 0x14) = {{-1, 0, 0}};
    if (curb > 0 && Location(p)[0] + (*d)[0] > curb) {         // lifted over it, the whole way, and 0.1 (its share of it) back from its front (012B7860, StepUp)
        At<float>(hit, 0x20) = 0; At<Vec>(hit, 0x14) = {{-1, 0, 0}}; t = 1; curb += every; ++steps; Location(p)[0] -= (float)(0.1*(g_step ? Share(*g_step) : 1)); if (g_step) { g_step->pushed[0] -= 0.1; g_step->lifted = true; }
    }
    for (int i = 0; i < 3; ++i) Location(p)[i] += t*(*d)[i];
    if (deflect) Location(p)[0] += 1;
    if (teleport) At<unsigned>(p, 0x44) |= 0x100;
    return 1;
}

float friction;
bool braking, slope;
void __fastcall Simulate(void* p, void*, float dt, int) {
    Vec v = Velocity(p), old = v, from = Location(p);
    Vec a = At<Vec>(p, 0x10C);
    bool fall = Mode(p) == Fall || Mode(p) == Climb;
    if (fall) {
        for (int i = 0; i < 3; ++i) v[i] += a[i]*dt;
        Velocity(p) = v;
    } else {
        unsigned stack[32] = {};
        At<float>(stack, 0x50) = dt;
        At<float>(stack, 0x58) = friction;
        if (braking) {
            Braking(p);
            for (int i = 0; i < 2; ++i) v[i] -= 2*v[i]*dt*friction*At<float>(p, 0x710);
            if (Speed(v) < 10) v = {};
        } else {
            if (At<unsigned>(p, 0x41C) & 0x4000) {
                At<unsigned>(p, 0x41C) &= ~0x4000;
                At<Vec>(p, 0x10C) = a = {{6144, 0, 0}};
            }
            for (int i = 0; i < 3; ++i) {
                float drag = Mode(p) == Wall ? (i == 2 ? 0 : friction) : friction*0.1f;
                v[i] -= v[i]*dt*drag;
                v[i] += a[i]*dt;
            }
        }
        Velocity(p) = v;
        Integrate(p, stack);
        v = Velocity(p);
        if (Mode(p) == Walk) {
            void* volume = At<void*>(p, 0xE4);
            if (volume) v[0] += At<float>(volume, 0x1FC)*25*dt;
            WalkSpeed(p, v.v);
        }
    }
    Vec d;
    for (int i = 0; i < 3; ++i) d[i] = v[i]*dt;
    unsigned hit[20] = {};
    Sweep(nullptr, nullptr, p, &d, nullptr, 0, hit);
    if (slope) {
        Vec gravity = {{120*dt*dt, 0, -30*dt*dt}};
        SlopeSweep(nullptr, nullptr, p, &gravity, nullptr, 0, hit);
    }
    for (int i = 0; i < 3; ++i) Velocity(p)[i] = (Location(p)[i] - from[i]) / dt;
    if (Mode(p) == Walk) Velocity(p)[2] = 0;
    if (Mode(p) != Wall && Mode(p) != Fly) Restore(p);
    if (fall && (old[2] >= 0 || old[2] > Velocity(p)[2]))
        for (int i = 0; i < 3; ++i) Velocity(p)[i] = 2*Velocity(p)[i] - old[i];
}
void Tick(Pawn& p, float dt) {
    PreTick(dt);
    switch (Mode(&p)) {
    case Walk: Run<oWalk, Walk>(&p, nullptr, dt, 0); break;
    case Fall: Run<oFall, Fall>(&p, nullptr, dt, 0); break;
    case Wall: Run<oWall, Wall>(&p, nullptr, dt, 0); break;
    case Climb: Run<oClimb, Climb>(&p, nullptr, dt, 0); break;
    case Fly: Run<oFly, Fly>(&p, nullptr, dt, 0); break;
    }
}

void FreeMotion(int hz) {
    float dt = 1.f/hz;
    braking = false;
    friction = 0;
    Pawn p(Walk);
    Velocity(&p) = {{2, -2, 0}};
    for (int i = 0; i < hz; ++i) Tick(p, dt);
    double want = hz == 62 ? 62 * std::round(2*H*256)/256 : 2;
    Check("slow X", hz, Location(&p)[0]-50000, want, 0.004);
    Check("slow Y", hz, Location(&p)[1]+50000, -want, 0.004);
    if (hz != 62) Check("slow velocity", hz, Velocity(&p)[0], 2, 0.00001);
    Pawn ladder(Fly);
    Velocity(&ladder)[2] = -200;
    for (int i = 0; i < hz; ++i) Tick(ladder, dt);
    Check("ladder descent", hz, 50000-Location(&ladder)[2], 200, .1);
    for (int mode : {Fall, Climb}) {
        Pawn j(mode);
        Velocity(&j) = {{820, 2, 630}};
        At<Vec>(&j, 0x10C) = {{0, 0, -800}};
        float z = 50000, peak = z, vz = 630, x = z, vx = 820;
        for (int i = 0; i < 40; ++i) {
            float next = z + (vz - 800.f/62)/62;
            vz = 2*((next-z)*62)-vz;
            z = next;
            if (z > peak) peak = z;
            next = x + vx/62;
            vx = 2*((next-x)*62)-vx;
            x = next;
        }
        float top = 50000;
        for (int i = 0; i < 40*hz/62; ++i) {
            Tick(j, dt);
            if (Location(&j)[2] > top) top = Location(&j)[2];
        }
        Check("apex", hz, top-50000, peak-50000, (peak-50000)*0.01);
        Check("air range", hz, Location(&j)[0]-50000, x-50000, (x-50000)*0.01);
        if (hz != 62) Check("air drift", hz, Location(&j)[1]+50000, 80*H, 0.004);
    }
    printf("%d Hz  slow X %.4f  ", hz, Location(&p)[0]-50000);
}
void Stops(int hz) {
    braking = true;
    float dt = 1.f/hz;
    for (float f : {8.f, 0.8f}) {
        friction = f;
        int steps = f == 8 ? 40 : 82;
        float v = 720, x = 0;
        for (int i = 0; i < steps; ++i) {
            v -= v*f/62;
            if (v < 10) v = 0;
            x += v/62;
        }
        Pawn p(Walk);
        Location(&p)[0] = hz == 62 ? 0.f : 50000.f;
        float start = Location(&p)[0];
        Velocity(&p)[0] = 720;
        for (int i = 0; i < steps*hz/62; ++i) Tick(p, dt);
        double dx = Location(&p)[0]-start;
        Check("braking distance", hz, dx, x, x*0.01);
        Check("braking speed", hz, Velocity(&p)[0], v, v*0.01);
        printf("%s %.3f  ", f == 8 ? "brake" : "slide", dx);
    }
    braking = false;
}
void DriveTest(int hz) {
    float dt = 1.f/hz;
    friction = 8;
    Point points[11] = {};
    const float samples[] = {1000,1000,1000,1000,1000,674.839f,200,200,52,44.615f,0};
    for (int i = 0; i < 11; ++i) points[i] = {72.f*i, samples[i], 0, 0, 0};
    for (bool sprint : {false, true}) {
        auto input = [&](float speed, bool launch) {
            float a = 7*((sprint ? 400 : 127) - speed);
            if (sprint && !launch) {
                int i = (int)(speed/72);
                a = i >= 10 ? 0 : samples[i] + (samples[i+1]-samples[i])*(speed/72-i);
            }
            return (float)std::floor((a+0.8f*speed)*10 + 0.5)*0.1f;
        };
        float v = 0, x = 0;
        for (int i = 0; i < 62; ++i) {
            v += (input(v, i == 0) - .8f*v)/62;
            x += v/62;
        }
        Pawn p(Walk);
        At<Curve>(&p, 0x6D4) = {points, 11};
        float start = Location(&p)[0] = hz == 62 ? 0.f : 50000.f;
        for (int i = 0; i < hz; ++i) {
            Vec a = {{input(Velocity(&p)[0], i == 0), 0, 0}};
            At<Vec>(&p, 0x10C) = a;
            GetHistory(&p).input = {g_tick+1, sprint && i > 0, sprint && i == 0, a, sprint ? 1.f : .3f, 0, 0};
            Tick(p, dt);
        }
        double dx = Location(&p)[0]-start;
        Check("drive distance", hz, dx, x, x*0.01);
        Check("drive speed", hz, Velocity(&p)[0], v, v*0.01);
        printf("%s %.3f  ", sprint ? "sprint" : "walk", dx);
    }
    puts("");
}
void Other(int hz) {
    float dt = 1.f/hz;
    double left = 0, limit = 0, horizontal = 0;
    for (int i = 0; i < 2*hz/62; ++i)
        horizontal += 2*dt*AirControl(left, limit, horizontal, 153.6, 1000, dt);
    Check("air start", hz, horizontal, 2*H*(773.6 + 153.6), .001);
    for (bool incline : {false, true}) {
        friction = 0;
        slope = incline;
        Pawn p(Walk);
        unsigned char volume[0x210] = {};
        At<void*>(&p, 0xE4) = volume;
        At<float>(volume, 0x1FC) = incline ? 0.f : 4.8f;
        Velocity(&p)[0] = 20;
        Location(&p) = {};
        double v = 20, x = 0;
        for (int i = 0; i < 62; ++i) { v += 120*H; x += v*H; }
        for (int i = 0; i < hz; ++i) Tick(p, dt);
        Check("slope / volume distance", hz, Location(&p)[0], x, x*.01);
        Check("slope / volume speed", hz, Velocity(&p)[0], v, v*.01);
    }
    slope = false;
    friction = 0.05f;
    Pawn w(Wall);
    Location(&w) = {};
    Velocity(&w) = {{720, 0, 528}};
    At<Vec>(&w, 0x10C)[2] = -820;
    double z = 0, v = 528;
    for (int i = 0; i < 38; ++i) { v -= 820*H; z += v*H; }
    for (int i = 0; i < 38*hz/62; ++i) Tick(w, dt);
    Check("wall run rise", hz, Location(&w)[2], z, z*0.01);

    friction = 8;
    Pawn l(Walk);
    Location(&l) = {};
    At<unsigned>(&l, 0x41C) = 0x4000;
    for (int i = 0; i < 2*hz/62; ++i) {
        At<Vec>(&l, 0x10C)[0] = 320;
        GetHistory(&l).input = {g_tick+1, false, false, At<Vec>(&l, 0x10C), .1f, 0, 0};
        Tick(l, dt);
    }
    double speed = 6144*H + (320 - 6144*H*0.8)*H;
    Check("landing impulse", hz, Velocity(&l)[0], speed, 0.01*speed);
    float turn = -11998.8f*dt;
    Check("turn", hz, ReferenceTurn(turn, (int)turn, dt), -193, 0);
    Check("unrelated input", hz, ReferenceTurn(turn, 12, dt), 12, 0);
}
bool edgeHit;
Vec* __fastcall FakeEdge(void*, void*, Vec* out, Vec delta, Vec* edge) {
    (*edge)[0] = delta[0] + 20;
    *out = delta;
    if (edgeHit) (*out)[0] = 0;
    return out;
}
void Moves(int hz) {
    float dt = 1.f/hz;
    Pawn p(Walk);
    History& h = GetHistory(&p);
    Step s = {};
    s.pawn = &p; s.mode = Walk; s.dt = dt; s.history = &h;
    g_step = &s;
    for (bool hit : {false, true}) {
        Vec d = {{300*dt, -80*dt, 0}}, edge = {}, result;
        edgeHit = hit;
        EdgeProbe(&p, nullptr, &result, d, &edge);
        Check("edge probe X", hz, edge[0], 20+300*H, 1e-5);
        Check("edge sweep X", hz, result[0], hit ? 0 : d[0], 0);
        Check("edge sweep Y", hz, result[1], d[1], 1e-6);
    }
    g_step = nullptr;
    float left = 60;
    Pawn coil(Fall);
    for (int i = 0; i < hz && left > 0; ++i) {
        PreTick(dt);
        float args[] = {240*dt, left, dt};
        unsigned char move[0x1A0] = {};
        At<float>(move, 0x190) = 60;
        At<float>(move, 0x18C) = .25f;
        BoundCoil(move, args);
        left = args[1] - args[0];
        Vec d = {{0, 0, args[0]}};
        unsigned hit[20] = {};
        CoilSweep(nullptr, nullptr, &coil, &d, nullptr, 0, hit);
    }
    Check("coil boost", hz, Location(&coil)[2]-50000, 240*16*H, 0.03);
    Check("coil finished", hz, left <= 0, 1, 0);
    for (int control : {-1, 0, 1}) {
        pawn_moves::Turn t = {};
        int actual = 0, stock = 0, vector = 0, stockVector = 0;
        for (int i = 0; i < 62; ++i) {
            int step = (int)((7000-stock)*.2f/62) + control*(int)(2000.f/62);
            stock += step;
            stockVector = (stockVector + step) & ~3;
        }
        for (int i = 0; i < hz; ++i) {
            int step = t.Add(7000-actual, .2, control, dt, &vector);
            actual += step;
            vector = (vector + step) & ~3;
        }
        Check("slide heading", hz, actual, stock, std::abs(stock)*.01);
        Check("slide velocity yaw", hz, vector, stockVector, std::abs(stockVector)*.01);
    }
    pawn_moves::Turn bone = {};
    int actual = 0, stock = 0;
    for (int i = 0; i < 12; ++i) stock += (int)((4000-stock)*10.f/62);
    for (int i = 0; i < hz*12/62; ++i) actual += bone.Add(4000-actual, 10, 0, dt);
    Check("slide bone", hz, actual, stock, stock*.01);
    for (int goal : {100, -107, 8120}) {
        pawn_moves::Precise precise = {};
        actual = stock = 0;
        float time = .4f;
        for (int i = 0; i < 12; ++i) {
            stock += (int)((goal-stock)*((float)H/time));
            time -= (float)H;
        }
        time = .4f;
        for (int i = 0; i < hz*12/62; ++i) {
            actual += precise.Add((int16_t)(actual+32760), (int16_t)(32760+goal), time, dt);
            time -= dt;
        }
        Check("precise wrap", hz, actual, stock, 1);
    }
    double want = 100, height = 100;
    for (int i = 0; i < 12; ++i) want -= 2*H*want/(.4 - i*H);
    for (int i = 0; i < hz*12/62; ++i) height -= dt*pawn_moves::UpwardSpeed(height, .4 - i*dt, dt);
    Check("precise rise", hz, height, want, .001);
}
void ResetTests() {
    friction = 0;
    for (int i = 0; i < 7; ++i) {
        Pawn p(Walk);
        Velocity(&p)[0] = 2;
        Tick(p, 0.001f);
        Check("sub-ulp carry", 1000, GetHistory(&p).error.xyz[0], 0.002-1./256, 1e-8);
        if (i == 0) Location(&p)[0] += 1;
        if (i == 1) At<unsigned>(&p, 0x9C) = 1;
        if (i == 2) At<unsigned>(&p, 0x2C) = 1;
        if (i == 3) At<unsigned>(&p, 0x3C) |= 0x40;
        if (i >= 4) {
            blocked = i == 4;
            deflect = i == 5;
            teleport = i == 6;
            Tick(p, .002f);
            Check("preserve collision feedback", 1000, Velocity(&p)[0] == 2, 0, 0);
            blocked = deflect = teleport = false;
        }
        Check("discard residual", 1000, GetHistory(&p).error.xyz[0], 0, 0);
    }
}
void Regression() {
    // A one-second unimpeded jump. Compare the original float feedback with
    // the corrected free sweep at the same coordinates and gravity.
    for (int hz : {30, 62, 144, 1000, 3968}) {
        float dt = 1.f/hz;
        Pawn p(Fall);
        Velocity(&p) = {{2, 0, 630}};
        At<Vec>(&p, 0x10C)[2] = -800;
        float original = 50000, vz = 630, top = original, fixed = original;
        for (int i = 0; i < hz; ++i) {
            if (dt >= .0003f) {
                float next = original + (vz - 800*dt)*dt;
                float measured = (next-original)*(1/dt);
                vz = vz >= 0 || measured < vz ? 2*measured-vz : measured;
                original = next;
                if (original > top) top = original;
            }
            Tick(p, dt);
            if (Location(&p)[2] > fixed) fixed = Location(&p)[2];
        }
        printf("jump peak in first second %d Hz: original %.4f corrected %.4f\n", hz, top-50000, fixed-50000);
        Check("free jump", hz, fixed-50000, 123.516, 1.23);
        if (hz != 62) Check("slow air component", hz, Location(&p)[0]-50000, 2, .004);
    }
}
} // namespace

// The original's falling step (012C0980) on an endless slope, with what the game keeps between the player and a surface (a tenth of the move, 0.1 to
// 4 units), and with a second touch at once taken for being stuck, with a normal 3 degrees off. At other rates the speed after a touch comes from
// Slide. push: an area with a speed of its own, up to 5 units/s down the slope and along it.
struct Slid { double down, across, speed; };
static Slid SlideDown(double hz, double steep, double start, double side, double push, bool ours) {
    const double a = std::sin(steep), b = std::cos(steep), dt = hz == 62 ? H : 1/hz, g = 1600, share = ours ? dt/H : 1;
    double at[3] = {0, 0, 3/b}; Vec v = {{0, (float)side, (float)-start}}; Slide slide{};
    const double area[3] = {push*share, push/2*share, 0};
    for (int i = 0; i < (int)std::lround(1/dt); ++i) {
        const Vec old = v; Vec w; w[2] = (float)(v[2] - g*dt/2); for (int k = 0; k < 3; ++k) w[k] = (float)((k < 2 ? v[k] : w[2]) + area[k]);
        double move[3], len = 0; for (int k = 0; k < 3; ++k) { move[k] = w[k]*dt; len += move[k]*move[k]; } len = std::sqrt(len);
        const double height = at[0]*a + at[2]*b, into = -(move[0]*a + move[2]*b); const double from[3] = {at[0], at[1], at[2]};
        if (ours) slide.Tick(old, w, dt);
        if (into <= 0 || height/into >= 1) { for (int k = 0; k < 3; ++k) { at[k] += move[k]; v[k] = (float)(2.*w[k] - old[k]); } continue; }
        const double time = std::fmax(0, height/into - std::fmin(std::fmax(0.1, 0.1/len), 4/len));
        const bool stuck = ours && time <= 0 && slide.on && slide.since < .005;
        const double lean = steep - (stuck ? 0.056 : 0), na = std::sin(lean), nb = std::cos(lean), off = -(move[0]*na + move[2]*nb);
        const Vec normal = {{(float)na, 0, (float)nb}};
        const double along[3] = {move[0] + off*na, move[1], move[2] + off*nb};
        for (int k = 0; k < 3; ++k) at[k] = (double)(float)(at[k] + 70000 + time*move[k] + (1 - time)*along[k]) - 70000;      // far out in a level
        if (ours) v = slide.Touch(old, w, normal, time, dt);
        else {
            for (int k = 0; k < 3; ++k) v[k] = (float)((at[k] - from[k])/dt);
            if (old[2] >= 0 || v[2] < old[2]) v[2] = (float)(2.*v[2] - old[2]);
        }
    }
    return {at[0], at[1], v[0]};
}
static void TestSteepRoof(double hz) {
    if (hz < 62) return;                                                      // longer ticks are left to the original
    for (double degrees : {28., 46., 51., 60., 75.}) {
        const double steep = degrees*3.14159265358979/180;
        for (double push : {0., 5.}) {
            const Slid stock = SlideDown(62, steep, 0, 100, push, false), now = SlideDown(hz, steep, 0, 100, push, hz != 62);
            const double wide = hz > 2000 ? 8 : 1.5;                          // steps of 0.025 on a grid of 0.008
            Check(push ? "down a steep roof, pushed" : "down a steep roof", hz, now.down, stock.down, stock.down*.02 + 1.5);
            Check(push ? "speed down a steep roof, pushed" : "speed down a steep roof", hz, now.speed, stock.speed, stock.speed*.03);
            Check(push ? "sideways on a steep roof, pushed" : "sideways on a steep roof", hz, now.across, stock.across, stock.across*.02 + wide);
        }
        // where in the tick it lands matters in the original too: compare the average
        double stock = 0, now = 0;
        for (int i = 0; i < 32; ++i) { stock += SlideDown(62, steep, 300 + i, 0, 0, false).speed/32; now += SlideDown(hz, steep, 300 + i, 0, 0, hz != 62).speed/32; }
        Check("falling onto a steep roof", hz, now, stock, stock*.02);
    }
    for (float rise : {40.f, 1.f, 0.f, -1.f, -300.f}) {                       // whatever the game does with the speed afterwards, the one we want comes out
        Pawn p(Fall); History history{}; const float dt = (float)(1/hz); if (hz == 62) break;
        Step s{}; s.player = true; s.dt = dt; s.history = &history; s.initial = {{-300, 0, rise}}; s.wanted = {{-300, 0, rise - 1600*dt - 45}}; s.normal = {{.8f, 0, .6f}};
        const double into = -(s.wanted[0]*.8 + s.wanted[2]*.6);
        for (int k = 0; k < 3; ++k) { s.start[k] = Location(&p)[k]; Location(&p)[k] += (float)((s.wanted[k] + into*s.normal[k])*dt); Velocity(&p)[k] = (Location(&p)[k] - s.start[k])/dt; }
        const Vec measured = Velocity(&p); Slide same{}; const Vec want = same.Touch(s.initial, s.wanted, s.normal, s.time, s.dt);
        Check("the roof is seen", hz, Slides(s, &p), 1, 0); Vec v = Velocity(&p);
        if (rise >= 0 || v[2] < rise) { v[0] = 2*v[0] - measured[0]; v[1] = 2*v[1] - measured[1]; v[2] = 2*v[2] - rise; }
        Check("speed after the game's own step, down", hz, v[2], want[2], .01); Check("speed after the game's own step, across", hz, v[0], want[0], .01);
    }
    Vec up = {{0, 0, -300}}, out = {{30, 0, -300}}, roof = {{0.777f, 0, 0.629f}};     // pushed out of it by 30 units/s
    Vec now = Unbounce(out, up, roof); double left = 0; for (int k = 0; k < 3; ++k) left += now[k]*roof[k];
    Check("no speed out of the roof", hz, left <= 1e-3, 1, 0);
}

// Pressing along a wall (normal -X) at an angle, against the stock slide: speed keeps its size when the angle is below 45 degrees.
void AlongWall(int hz) {
    double dt = hz == 62 ? H : 1.0/hz, push = 4150, drag = 0.8;
    double stock = 500; for (int i = 0; i < 62; ++i) stock = std::hypot(stock - stock*drag*H, push*H);
    double v = 500, in = 0, last = 0, clock = 0; int gap = 0;
    for (int i = 0; i < hz; ++i) {
        double t = v - v*drag*dt, n = in + push*dt; clock += dt;
        if (hz > 200 && gap) { --gap; v = t; in = n; continue; }        // free ticks between two touches
        Vec out = Scrape({{0, (float)-t, 0}}, {{(float)in, (float)-v, 0}}, {{(float)n, (float)-t, 0}}, {{(float)(push*H), (float)(v*drag*H), 0}}, {{-1, 0, 0}}, clock - last);
        v = -out[1]; in = 0; last = clock; gap = 1;
    }
    if (hz >= 62) Check("speed along a wall", hz, v, stock, stock*0.015);
    Vec none{}, wall = {{-1, 0, 0}};
    Vec hit = Scrape({{0, -400, 0}}, {{185, -507, 0}}, {{185, -507, 0}}, none, wall, 1); Check("first contact keeps speed", hz, -hit[1], std::hypot(185., 507.), 0.01);
    Vec steep = Scrape({{0, -200, 0}}, {{500, -200, 0}}, {{500, -200, 0}}, none, wall, 1); Check("steep contact loses it", hz, -steep[1], 200, 0.01);
    Vec corner = Scrape({{0, -20, 0}}, {{185, -507, 0}}, {{0, -507, 0}}, none, wall, 0.001); Check("corner stops", hz, -corner[1], 20, 0.01);
    Vec back = Unbounce({{-73, -10, 0}}, {{12, -10, 0}}, wall); Check("no bounce", hz, back[0], 0, 1e-4); Check("no bounce, along", hz, back[1], -10, 1e-4);
}
// Running up onto things: the original loses 0.1 unit of distance each time, whatever the tick. Stairs 40 units apart, and one curb.
void Steps(int hz) {
    friction = 0; braking = false; const float dt = hz == 62 ? (float)H : 1.f/hz;
    for (double gap : {1e9, 40.0}) for (float place : {0.f, 30000.f}) {
        Pawn p(Walk); Location(&p)[0] = place; Velocity(&p)[0] = 700; curb = place + 100; every = gap; steps = 0;
        for (int i = 0; i < hz; ++i) Tick(p, dt);
        const double lost = 0.1*62; double want = 700 - steps*lost; curb = 0;
        Check(gap > 1e6 ? "speed after a curb" : "speed after stairs", hz, Velocity(&p)[0], want, 7);
        Check("stepped", hz, steps > 0, 1, 0);
    }
    Pawn w(Walk); Velocity(&w)[0] = 700; blocked = true; Tick(w, dt); blocked = false;
    Check("a wall still stops", hz, Velocity(&w)[0] < 200, 1, 0);
}
int main() {
    oWalk = oFall = oClimb = oWall = oFly = Simulate;
    oMove = FakeMove;
    oEdge = FakeEdge;
    g_installed = true;
    for (int hz : {31, 62, 124, 496, 992, 3968}) {
        FreeMotion(hz);
        Stops(hz);
        DriveTest(hz);
        Other(hz);
        Moves(hz);
        AlongWall(hz);
        TestSteepRoof(hz);
        Steps(hz);
    }
    ResetTests();
    Regression();
    printf("pawn physics: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
