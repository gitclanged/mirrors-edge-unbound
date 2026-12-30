// Native arithmetic at equal elapsed times. No game process, no live hooks.
#include "../src/rate/moves_native.cpp"
#include "../src/phys/rate.cpp"
#include <cstdio>

namespace ub {
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchBytes(uintptr_t, const void*, const void*, size_t, const char*) { return true; }
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { return true; }
ModuleReg::ModuleReg(Module*) {}
}
static int fails, checks;
static void Check(const char* what, int hz, double got, double want, double tol) {
    ++checks;
    if (!(std::abs(got-want) <= tol)) {
        ++fails;
        printf("FAIL %s at %d Hz  got %.9g  stock %.9g  limit %.5g\n", what, hz, got, want, tol);
    }
}

// Exercise the actual x86 multiply sites as well. Supply a synthetic stack
// with the original dt offset and route the continuation back to the test.
__declspec(naked) static void Resume() { __asm ret }
__declspec(naked) static float ZipStub(float) {
    __asm {
        sub esp, 78h
        movss xmm1, upper
        movaps xmm2, xmm1
        movaps xmm3, xmm1
        call ZipStep
        add esp, 78h
        movss [esp+4], xmm1
        fld dword ptr [esp+4]
        ret
    }
}
__declspec(naked) static float WindStub(float) {
    __asm {
        sub esp, 60h
        call Wind
        add esp, 60h
        movss [esp+4], xmm4
        fld dword ptr [esp+4]
        ret
    }
}

static Swing StockSwing(Swing s, int input) {
    double w = (s.speed - 10*h*std::sin(s.angle))*(1-.8*h);
    if (input == 3 && w >= 0) w += 3*h;
    if (input == 4 && w <= 0) w -= 3*h;
    double bound = 4.25*std::cos(s.angle);
    if (s.angle > 0) w = std::min(w, bound);
    if (s.angle < 0) w = std::max(w, -bound);
    return {s.angle + w*h, w};
}
static void TestSwing(int hz, Swing start, int input) {
    Swing a = start, b = start;
    for (int i = 0; i < 62; ++i) a = StockSwing(a, input);
    for (int i = 0; i < hz; ++i) {
        b = AdvanceSwing(b, 4.25, input, 1./hz);
        b = {(float)b.angle, (float)b.speed};
    }
    Check("swing angle", hz, b.angle, a.angle, .01*std::abs(a.angle));
    Check("swing speed", hz, b.speed, a.speed, .01*std::abs(a.speed));
    printf("  swing input %d, initial w %.2f  angle %.6f/%.6f  w %.6f/%.6f\n",
           input, start.speed, b.angle, a.angle, b.speed, a.speed);
}
static void TestMoves(int hz) {
    float dt = 1.f/hz;
    TestSwing(hz, {-1,2}, 0);
    TestSwing(hz, {-1,4.25}, 0);
    TestSwing(hz, {-1,4.25}, 3);
    TestSwing(hz, {1,-4.25}, 4);
    double residual = 1, expected = 1;
    for (int j = 1; j <= 6; ++j) expected *= 1-j*h/.15;
    for (int j = 1; j <= 6*hz/62; ++j) residual *= 1-EntryFraction(j*dt, .15f, dt);
    Check("entry remaining", hz, residual, expected, 1e-5);
    float pivot = 1;
    for (int j = 0; j < hz; ++j) pivot -= pivot*PivotDt(dt)*2;
    Check("pivot", hz, pivot, std::pow(1-2*h,62), 1e-5);

    double stockBeam = .1;
    float beam = .1f;
    for (int j = 0; j < 62; ++j) stockBeam += 1.05*h*std::sin(stockBeam*1.57079632679);
    for (int j = 0; j < hz; ++j)
        beam += (float)BalanceDelta(beam, 1.05*std::sin(beam*1.57079632679), 1.05, dt);
    Check("balance", hz, beam, stockBeam, .0001);
    Check("beam flat", hz, BalanceDelta(0, -2, 0, dt), -2*dt, 1e-8);
    double crossing = Crossing(-.9999, -1, 1.05);
    Check("danger crossing", hz, -.9999 + BalanceDelta(-.9999,-1,1.05,crossing), -1, 1e-9);
    Check("zipline stack", hz, ZipStub(dt), ZipFraction(dt), 0);
    printf("  entry residual %.6f/%.6f  balance %.6f/%.6f\n", residual, expected, beam, stockBeam);
    double x = 0, error = 1;
    for (int j = 0; j < hz; ++j) {
        double correction = error * ZipFraction(dt);
        double along = std::sqrt(std::max(0., 300.*300*dt*dt-correction*correction));
        x += along;
        error -= correction;
        if (!j) Check("zipline correction speed", hz, correction/dt, std::min(hz,62), 1e-4);
    }
    Check("zipline progress", hz, x, 300*(1-h)+std::sqrt(300*300*h*h-1), .15);
    Check("zipline error", hz, error, 0, .001);
}

static int Command(int axis, int error, int speed) {
    float gain[] = {5, 1.3f, 8};
    return std::clamp((int)(((axis ? 2 : 1)*error - speed)*gain[axis]), -10000, 10000);
}
static void TestFlight(int hz) {
    double phase = 0, turnResidue = 0, velocityResidue = 0, distance = 0, v = 120;
    int hover = 0;
    for (int j = 0; j < hz; ++j) {
        hover += Units(phase, 80.*62/hz);
        double next = v + 300./hz;
        distance += FlightDelta(v, next, 1./hz);
        v = next;
    }
    Check("hover phase", hz, hover, 62*80, 0);
    double stockDistance = 0;
    for (int j = 1; j <= 62; ++j) stockDistance += (120+300*h*j)*h;
    Check("flight", hz, distance, stockDistance, 1e-5);
    double q = std::pow(.2f,h);
    HoverMotion actual = {30, -80, 0}, expected = actual;
    for (int i = 0; i < 62; ++i) {
        expected.acceleration = expected.acceleration*q + 300*h;
        expected.velocity = expected.velocity*q + expected.acceleration*h;
        expected.distance += expected.velocity*h;
    }
    for (int i = 0; i < hz; ++i) {
        auto step = HoverAxis(actual.acceleration, actual.velocity, 300, 1./hz);
        actual = {(float)step.acceleration, (float)step.velocity, actual.distance + step.distance};
    }
    Check("hover acceleration", hz, actual.acceleration, expected.acceleration, .002);
    Check("hover velocity", hz, actual.velocity, expected.velocity, .002);
    Check("hover distance", hz, actual.distance, expected.distance, .002);
    for (int axis = 0; axis < 3; ++axis) {
        int stockSpeed = 0, stockAngle = 0, speed = 0, angle = 0;
        turnResidue = velocityResidue = 0;
        int target = axis == 1 ? 12000 : -2600;
        for (int j = 0; j < 62; ++j) {
            int error = target - stockAngle;
            stockSpeed += (int)(Command(axis,error,stockSpeed)*stock);
            double damping = (stockSpeed > 0) == (error > 0) ? .8f : axis ? .1f : .2f;
            stockSpeed = (int)(stockSpeed*std::pow(damping,stock));
            stockAngle += (int)(stockSpeed*stock);
        }
        for (int j = 0; j < hz; ++j) {
            int error = target - angle;
            angle += TurnAxis(speed, velocityResidue, turnResidue, error, Command(axis,error,speed), axis, 1./hz);
        }
        printf("  turn %d  angle %d/%d  speed %d/%d\n", axis, angle, stockAngle, speed, stockSpeed);
        Check("helicopter angle", hz, angle, stockAngle, .01*std::abs(stockAngle));
        Check("helicopter speed", hz, speed, stockSpeed, .01*std::abs(stockSpeed));
    }
}

static void TestPhysics(int hz) {
    float dt = 1.f/hz;
    Check("wind stack", hz, WindStub(dt), WindScale(dt), 0);
    Check("kinematic speed threshold", hz, PoseTolerance(.0001f,dt)/dt, .0062, 1e-7);
    Check("readback speed threshold", hz, std::sqrt(SquaredTolerance(dt))/dt, .62, 1e-6);
    double wind = 0, spin = 0, fraction = 0, last = 0, alignment = .8;
    float grow = 100, shrink = 100, plus = 0, minus = 100;
    int ticks = 0;
    const float omega[3] = {.2f,0,0};
    HoldSlide(0, last, true);
    for (int i = 1; i <= hz; ++i) {
        float axis[3] = {};
        spin += Spin(axis, omega, 0, dt);
        if (i*62 <= 4*hz) alignment -= Alignment(std::sin(alignment), .1, Steps(dt));
        wind += WindScale(dt);
        ticks = SleepTicks(ticks, fraction, dt);
        Check("mesh asleep", hz, ticks, std::min(6, i*62/hz), 0);
        Check("slide latch", hz, HoldSlide(i*(double)dt,last,false), i*62 < hz, 0);
        grow = CullLimit(grow, true, dt);
        shrink = CullLimit(shrink, false, dt);
        plus = Budget(plus, 10000, 0, dt);
        minus = Budget(minus, 0, 10000, dt);
    }
    Check("wind", hz, wind, .62, 1e-6);
    Check("free spin", hz, spin, .2, 1e-5);
    Check("surface alignment", hz, alignment, .4, .004);
    double g = 100, s = 100, p = 0, m = 100;
    for (int j = 0; j < 62; ++j) { g *= 1.01; s *= .99; p += p*.1+1; m -= m*.1; }
    Check("cull expand", hz, grow,g,.01);
    Check("cull shrink", hz, shrink,s,.01);
    Check("fade increase", hz, plus,p,1);
    Check("fade decrease", hz, minus,m,.0001);
    printf("  wind %.6f  spin %.6f  cull %.5f/%.5f  fade %.4f/%.4f\n", wind, spin, grow, g, plus, p);
}

static float seen;
static void __fastcall Observe(void*, void*, float) { seen = feedbackDt; }
static void TestBatches() {
    unsigned system[32] = {};
    oParticles = Observe;
    Particles(system,nullptr,stock);
    Particles(system,nullptr,0);
    system[0x68/4] = 1;
    Particles(system,nullptr,3*stock);
    Check("feedback after inactive update", 62, seen, 4*stock, 1e-7);
    Particles(system,nullptr,0);
    Check("feedback consumed once", 62, seen, 0, 0);
    Check("feedback scope restored", 62, feedbackDt, stock, 0);
    float axis[3] = {.1f,0,0}, omega[3] = {};
    Check("no rotation at zero time", 62, Spin(axis,omega,.7f,0), 0, 0);
    Check("batched contact", 62, Spin(axis,omega,.7f,4*stock), .4, 1e-6);
    float still[3] = {}, slow[3] = {0,.05f,0};
    Check("angular dead zone", 62, Spin(still,slow,0,4*stock), 0, 0);
}

// The original steers while its flag is set and always adds SideControl * dt.
static double g_side;
static void __fastcall StockRoof(void* move, void*, float dt) {
    if (At<unsigned>(At<char*>(move, 0x3C), 0x41C) & 0x10000) { g_side += 350.*dt; At<float>(At<char*>(move, 0x3C), 0x72C) = 1; }     // and falls from here
}
static void TestRoof(int hz) {
    static char move[0x200], pawn[0x800];
    const float dt = hz == 62 ? stock : 1.f/hz;
    At<char*>(move, 0x3C) = pawn;
    oRoofSteer = StockRoof;
    unsigned& flags = At<unsigned>(pawn, 0x41C);
    g_side = 0;
    int held = 0;
    for (int i = 0; i < hz; ++i) {                             // one second on the roof, a touch every 25 ms at most
        const bool touch = hz <= 62 || i % std::max(1, hz/40) == 0;
        flags = 0x20u | (touch ? 0x10000u : 0u);
        RoofSteer(move, nullptr, dt);
        held += flags != (0x20u | (touch ? 0x10000u : 0u));    // never visible outside
    }
    Check("roof steering", hz, g_side, 350, 1);
    Check("roof flag restored", hz, held, 0, 0);
    g_side = 0; At<float>(pawn, 0x72C) = 7;
    for (int i = 0; i < hz; ++i) { flags = 0; RoofSteer(move, nullptr, dt); } // left the roof: ends within two stock steps
    Check("roof left", hz, g_side, 0, hz <= 62 ? 0 : 350*2*h + .01);
    Check("falls from the last real touch", hz, At<float>(pawn, 0x72C), 7, 0);
}

int main() {
    oZip = (void*)Resume;
    projectWind = (uintptr_t)Resume;
    const int rates[] = {31,62,124,496,992,3968};
    for (int hz : rates) {
        printf("%d Hz, corrected/stock\n", hz);
        TestMoves(hz);
        TestFlight(hz);
        TestPhysics(hz);
        TestRoof(hz);
    }
    TestBatches();
    Check("cull saturated", 62, CullLimit(FLT_MAX,true,stock), FLT_MAX, 0);
    Check("zero dt", 62, Budget(42,4,0,0), 42, 0);
    Check("event limit", 31, Budget(10,1,0,2*stock), 11, 0);
    Check("batch fade", 62, Budget(100,0,100,4*stock), 65.61, .0001);
    Check("batch align", 62, Alignment(std::sin(.8),.1,4), .4, 1e-6);
    Check("no step", 62, Alignment(std::sin(.8),.1,0), 0, 0);
    double last = 0;
    HoldSlide(2, last, true);
    Check("skipped scene", 62, HoldSlide(2,last,false), 1, 0);
    Check("catch-up", 62, HoldSlide(2+2*h,last,false), 0, 0);
    printf("%d checks, %d failures\n", checks, fails);
    return fails != 0;
}
