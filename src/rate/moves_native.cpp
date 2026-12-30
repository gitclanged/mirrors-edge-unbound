// Only replace arithmetic inside the move ticks. All four are thiscall(self, float dt), ret 4.
// The naked entries below are jumps, with the game's stack still in place. At the reference
// delta leave the original instructions in charge, including their x87/SSE rounding.
#include "../core/core.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr double h = ub::kStockDt;
constexpr float stock = (float)h;
constexpr float rate = 62.f, upper = 1.f, lower = -1.f;
using ub::At;

// P14. A stock step applies gravity BEFORE damping and the player's push AFTER it.
// Integrate the geometric series for velocity and post-step angle. The last term
// accounts for gravity changing with angle. Re-evaluate the unilateral speed bound
// on long steps, without ticking the pawn or running any events more than once.
struct Swing { double angle, speed; };
Swing AdvanceSwing(Swing s, double limit, int input, double dt) {
    constexpr double q = 1 - .8 * h;
    while (dt > 0) {
        double d = std::min(h, dt);
        double g = -10 * std::sin(s.angle), c = std::cos(s.angle);
        // Test the sign at the midpoint of the unused part of a full kick.
        double kicked = s.speed + g*(h+d)*.5;
        double push = (input == 3 && kicked >= 0) ? 3 : (input == 4 && kicked <= 0) ? -3 : 0;
        double equilibrium = (q*g + push) / .8;
        double decay = -std::expm1(std::log(q) * (d/h));
        double change = (equilibrium - s.speed) * decay;
        double travel = d*equilibrium - h*q*change / (1-q);
        double w = s.speed + change - 5*q*c*s.speed*d*(d-h);
        if (s.angle != 0) {
            double sign = s.angle > 0 ? 1 : -1;
            // Two cases. During sustained contact with the limit, stock
            // publishes the bound from the beginning of the step. On first
            // contact the unused part of the braking kick is still to come.
            double sustained = limit * std::cos(s.angle + (d-h)*w);
            double entering = limit*c - sign*(h-d)*.8*(equilibrium-w);
            double bound = std::max(entering, sustained);
            if (sign*w > bound) {
                double slope = -sign * limit * std::sin(s.angle);
                travel = sign * limit * c * d * (1 + .5*slope*(d-h));
                w = sign * bound;
            }
        }
        s.angle += travel;
        s.speed = w;
        dt -= d;
    }
    return s;
}

float EntryFraction(float elapsed, float duration, float dt) {
    if (!(dt > 0) || !(elapsed > 0)) return 0;
    if (!(duration > 0) || elapsed >= duration) return 1;
    if (dt == stock) return elapsed / duration;
    // Each reference interval multiplies the remaining distance by 1 - j*h/T.
    // Only integrate the portion of each interval covered by this update.
    double t = std::max(0., (double)elapsed-dt), residual = 1;
    for (double j = std::floor(t/h)+1; t < elapsed; ++j) {
        double end = std::min(j*h, (double)elapsed);
        if (j*h >= duration) return 1;
        residual *= std::pow(1 - j*h/duration, (end-t)/h);
        t = end;
    }
    return (float)(1-residual);
}
float PivotDt(float dt) {
    return dt == stock ? dt : (float)(-.5 * std::expm1(std::log1p(-2*h) * (dt/h)));
}
float __fastcall Pendulum(void* move, void*, float dt) {
    auto pawn = At<void*>(move, 0x3C);
    int input = At<unsigned>(move, 0x1C8) & 6 ? 0 : At<uint8_t>(pawn, 0x505);
    auto& speed = At<float>(move, 0x190);
    auto s = AdvanceSwing({At<float>(move, 0x19C), speed}, At<float>(move, 0x194), input, dt);
    speed = (float)s.speed;
    return (float)s.angle;
}
void *oSwing, *oEntry, *oPivot;
uintptr_t clampAngle = 0x120B957, applyBlend = 0x120BA93, applyPivot = 0x120BB6A;
__declspec(naked) void SwingStep() {
    __asm {
        // Reached only outside the entry blend. Leave old angle in XMM2 and the
        // stack temporary for the native sign-change event and restore turn flags.
        movss xmm0, [esp+24h]
        comiss xmm0, stock
        je original
        push [esp+24h]
        mov ecx, esi
        call Pendulum
        fstp dword ptr [esp+4]
        movss xmm0, [esp+4]
        movss xmm2, [esi+19Ch]
        movss [esp+4], xmm2
        xorps xmm3, xmm3
        mov edx, [esi+1C8h]
        jmp dword ptr [clampAngle]
    original:
        jmp dword ptr [oSwing]
    }
}
__declspec(naked) void SwingEntry() {
    __asm {
        movss xmm0, [esp+24h]
        comiss xmm0, stock
        je original
        // XMM1..3 hold target minus pawn, EAX is the pawn.
        push eax
        sub esp, 12
        movss [esp], xmm1
        movss [esp+4], xmm2
        movss [esp+8], xmm3
        push [esp+34h]
        push [esi+13Ch]
        push [esi+88h]
        call EntryFraction
        fstp dword ptr [esp]
        movss xmm0, [esp]
        add esp, 12
        movss xmm1, [esp]
        movss xmm2, [esp+4]
        movss xmm3, [esp+8]
        add esp, 12
        pop eax
        jmp dword ptr [applyBlend]
    original:
        jmp dword ptr [oEntry]
    }
}
__declspec(naked) void SwingPivot() {
    __asm {
        sub esp, 12
        movss [esp], xmm0
        movss [esp+4], xmm1
        movss [esp+8], xmm2
        push [esp+30h]
        call PivotDt
        fstp dword ptr [esp]
        movss xmm3, [esp]
        add esp, 4
        movss xmm0, [esp]
        movss xmm1, [esp+4]
        movss xmm2, [esp+8]
        add esp, 12
        jmp dword ptr [applyPivot]
    }
}

// P15. The control, external force and camera terms are already in F. Only
// gravity*sin(pi*b/2) varies with balance. Raise the local affine map to dt/h.
double BeamSlope(double b, double gravity) {
    constexpr double k = 1.5707963267948966;
    return k * gravity * std::cos(k*b);
}
double BalanceDelta(double b, double force, double gravity, double dt) {
    double slope = BeamSlope(b, gravity);
    if (std::abs(slope) < 1e-8 || h*slope <= -1) return dt*force;
    return force*std::expm1(std::log1p(h*slope)*(dt/h))/slope;
}
double Crossing(double b, double force, double gravity) {
    double slope = BeamSlope(b, gravity);
    double linear = (std::copysign(1., force)-b)/force;
    if (std::abs(slope) < 1e-8 || h*slope <= -1) return linear;
    return h*std::log1p(slope*linear)/std::log1p(h*slope);
}
float __fastcall Beam(void* move, void*, float force, float scale, float dt) {
    float b = At<float>(move, 0x198);
    float gravity = scale * At<float>(move, 0x1B4);
    float next = (float)(b + BalanceDelta(b, force, gravity, dt));
    unsigned& flags = At<unsigned>(move, 0x194);
    if (!(flags & 2) && std::abs(b) < 1 && std::abs(next) >= 1 && dt > 0 && force != 0) {
        // The existing danger branch adds dt immediately. Subtract the
        // part before crossing, leaving its strict timeout and event intact.
        flags |= 2;
        At<float>(move, 0x19C) = -std::clamp((float)Crossing(b, force, gravity), 0.f, dt);
    }
    return next;
}
void* oBalance;
uintptr_t clampBalance = 0x120A46F;
__declspec(naked) void BalanceStep() {
    __asm {
        movss xmm1, [esp+30h]
        comiss xmm1, stock
        je original
        push [esp+30h]
        push [esp+0Ch]
        sub esp, 4
        movss [esp], xmm0
        mov ecx, esi
        call Beam
        fstp dword ptr [esp+10h]
        movss xmm0, [esp+10h]
        movss xmm1, [esp+30h]
        movss xmm2, lower
        movss xmm3, upper
        jmp dword ptr [clampBalance]
    original:
        jmp dword ptr [oBalance]
    }
}

// P16. At 120975C XMM1..3 are endpoint minus hand, projected off the
// segment. XMM0 is max(speed,MinZipVelocity)*dt. The native code subtracts
// the squared correction from that budget, then divides the sum by dt at
// 12098BF. Bound correction speed to the reference speed BEFORE both uses.
// Leave the tangent, endpoint search, gravity, impacts and look-ahead alone.
inline float ZipFraction(float dt) { return std::min(1.f, dt*rate); }
void* oZip;
__declspec(naked) void ZipStep() {
    __asm {
        movss xmm7, [esp+80h]
        comiss xmm7, stock
        jae original
        mulss xmm7, rate
        mulss xmm1, xmm7
        mulss xmm2, xmm7
        mulss xmm3, xmm7
    original:
        jmp dword ptr [oZip]
    }
}


// P17. Keep the sub-unit residues outside the engine's integer rotators. A
// direct-mapped slot is tagged with the actor so collisions can only lose
// fractions. These are single-threaded TdPawn/vehicle movement callbacks.
struct Rotor {
    double phase[2], turn[3], velocity[3], position[3];
};
Rotor& Helicopter(void* actor) {
    struct Slot { void* owner; Rotor state; };
    static Slot slots[256];
    auto& s = slots[At<unsigned>(actor, 4) & 255];
    if (s.owner != actor) s = {actor, {}};
    return s.state;
}
int Units(double& remainder, double amount) {
    double sum = remainder + amount;
    int n = (int)std::round(sum);
    remainder = sum-n;
    return n;
}
void __fastcall Hover(void* actor, void*, float dt) {
    auto& state = Helicopter(actor);
    At<int>(actor, 0x56C) += Units(state.phase[0], 80 * (dt/h));
    At<int>(actor, 0x574) += Units(state.phase[1], 112 * (dt/h));
}
double FlightDelta(double before, double after, double dt) {
    // Post-update velocity rectangle at h, exact for constant acceleration.
    return after*dt + .5*(before-after)*(dt-h);
}

// In hover the same q=.2^h damps both a and v. With the controller's
// current force held, a'=q*a+F*h, v'=q*v+h*a', x'=x+h*v'. Sum q^j
// and j*q^j to get all three values for a fractional number of steps.
struct HoverMotion { double acceleration, velocity, distance; };
HoverMotion HoverAxis(double a, double v, double force, double dt) {
    double r = dt/h, q = std::pow(.2f, h), decay = std::pow(.2f, dt);
    double sum = (1-decay)/(1-q), s1 = q*sum, s2 = (s1-r*q*decay)/(1-q);
    double steady = force*h/(1-q), offset = a-steady;
    return {a*decay + force*h*sum,
            decay*(v + dt*offset) + h*steady*sum,
            h*(v*s1 + h*offset*s2 + h*steady*(r-s1)/(1-q))};
}
bool hoverReady;
void __fastcall Thrust(void* actor, float* frame) {
    double dt = frame[0x70/4];
    for (int i = 0; i < 3; ++i) {
        auto& a = At<float>(actor, 0x10C + 4*i);
        auto& v = At<float>(actor, 0x100 + 4*i);
        auto& saved = frame[0x48/4+i];
        auto m = HoverAxis(saved, frame[0x60/4+i], a/dt, dt);
        a = (float)m.acceleration;
        v = (float)m.velocity;
        saved = (float)(m.distance-v*dt);
    }
}
void __fastcall Fly(void* actor, float* frame) {
    auto& state = Helicopter(actor);
    double dt = frame[0x70/4];
    bool hovering = hoverReady && dt > 0 && (At<unsigned>(actor, 0x588) & 1);
    for (int i = 0; i < 3; ++i) {
        double v = At<float>(actor, 0x100 + 4*i);
        double x = At<float>(actor, 0xE8 + 4*i) + state.position[i]
                 + (hovering ? v*dt + frame[0x48/4+i] : FlightDelta(frame[0x60/4+i], v, dt));
        frame[0x30/4+i] = (float)x;
        state.position[i] = x - frame[0x30/4+i];
    }
}

// The stock controller truncates acceleration*h, then damped velocity, then
// velocity*h. Keep the stock dead zones. Locally the velocity map has slope
// damping*(1-gain*h) outside acceleration saturation. Integrate its geometric
// series and carry both fractional changes across calls.
int TurnAxis(int& speed, double& dv, double& angle, int error, int accel, int axis, double dt) {
    double r = dt/h;
    int kick = (int)(accel*stock);
    int v = speed + kick;
    bool same = (v > 0) - (v < 0) == (error > 0) - (error < 0);
    double damp = std::pow(same ? .8f : axis ? .1f : .2f, h);
    int target = (int)(v*damp);
    double gain = std::abs(accel) == 10000 ? 0 : axis == 0 ? 5 : axis == 1 ? 1.3 : 8;
    double q = damp * (1 - gain*h);
    double change = (target-speed) * -std::expm1(std::log(q)*r)/(1-q);
    double travel = (int)(target*stock)*r + (change - (target-speed)*r)*h*q/(q-1);
    speed += Units(dv, change);
    return Units(angle, travel);
}
void __fastcall Turn(void* actor, int* frame, int pitch, int yaw, int roll, int pitchError, float dt) {
    auto& state = Helicopter(actor);
    int error[] = {pitchError, frame[0x18/4], frame[0x20/4]};
    int accel[] = {pitch, yaw, roll};
    for (int i = 0; i < 3; ++i) {
        int& speed = At<int>(actor, 0x560 + 4*i);
        frame[0x30/4+i] = TurnAxis(speed, state.velocity[i], state.turn[i], error[i], accel[i], i, dt);
    }
}
void *oHover, *oFly, *oTurn, *oSaveAcceleration, *oThrust;
uintptr_t hoverVector = 0x1230BC3, moveActor = 0x12310DF, rotateActor = 0x1231760;
uintptr_t speedCheck = 0x123102A;
__declspec(naked) void SaveAcceleration() {
    __asm {
        // ESP+48..50 is scratch in the hover branch. Let the three native
        // steering paths accumulate F*dt on zero, keeping their thresholds.
        cmp hoverReady, 0
        je original
        movss xmm1, [esp+70h]
        comiss xmm1, stock
        je original
        xorps xmm2, xmm2
        comiss xmm1, xmm2
        jbe original
        movss xmm1, [esi+10Ch]
        movss [esp+48h], xmm1
        movss xmm1, [esi+110h]
        movss [esp+4Ch], xmm1
        movss xmm1, [esi+114h]
        movss [esp+50h], xmm1
        xorps xmm0, xmm0
    original:
        jmp dword ptr [oSaveAcceleration]
    }
}
__declspec(naked) void ApplyThrust() {
    __asm {
        cmp hoverReady, 0
        je original
        test byte ptr [esi+588h], 1
        jz original
        comiss xmm0, stock
        je original
        xorps xmm1, xmm1
        comiss xmm0, xmm1
        jbe original
        mov ecx, esi
        mov edx, esp
        call Thrust
        movss xmm0, [esp+70h]
        jmp dword ptr [speedCheck]
    original:
        jmp dword ptr [oThrust]
    }
}
__declspec(naked) void HoverStep() {
    __asm {
        movss xmm0, [esp+70h]
        comiss xmm0, stock
        je original
        push [esp+70h]
        mov ecx, esi
        call Hover
        lea ecx, [esi+56Ch]
        lea eax, [esp+54h]
        jmp dword ptr [hoverVector]
    original:
        jmp dword ptr [oHover]
    }
}
__declspec(naked) void FlightStep() {
    __asm {
        comiss xmm0, stock
        je original
        mov ecx, esi
        mov edx, esp
        call Fly
        mov ecx, [esp+30h]
        mov edx, [esp+34h]
        movss xmm0, [esp+38h]
        xorps xmm3, xmm3
        jmp dword ptr [moveActor]
    original:
        jmp dword ptr [oFly]
    }
}
__declspec(naked) void TurnStep() {
    __asm {
        movss xmm0, [esp+70h]
        comiss xmm0, stock
        je original
        // Three clamped acceleration commands in EBX, EDI, ECX. Signed
        // pitch error in EBP, yaw/roll errors already saved by the game.
        mov edx, esp
        push [esp+70h]
        push ebp
        push ecx
        push edi
        push ebx
        mov ecx, esi
        call Turn
        mov eax, [esp+30h]
        mov ebp, [esp+34h]
        mov ebx, [esp+38h]
        mov ecx, [esi+0F4h]
        mov edx, [esi+0F8h]
        mov edi, [esi+0FCh]
        jmp dword ptr [rotateActor]
    original:
        jmp dword ptr [oTurn]
    }
}

// Slope slide (TdMove_RumpSlide, 01208D70). The stick steers only if the last physics step touched the roof. A stock step falls far
// enough into it to touch nearly every time. At 500 Hz a step falls about a thousandth of a unit, less than a position can hold, so
// half of the steps or more touch nothing and lose their steering. Between two touches the pawn is still on the roof.
struct RoofContact {
    double left{};
    // True if the roof counts as touched although this step did not reach it.
    bool Bridge(bool touched, double dt) {
        if (touched) { left = 2 * h; return false; }
        left -= dt;
        return dt < h && left > 0;                              // a long step reaches the roof by itself
    }
};
using RoofSteer_t = void(__fastcall*)(void*, void*, float);
RoofSteer_t oRoofSteer;
void __fastcall RoofSteer(void* move, void* edx, float dt) {
    static RoofContact contact;
    static void* last;
    if (move != last) { last = move; contact = {}; }
    char* pawn = At<char*>(move, 0x3C);
    if (dt == stock || !(dt > 0) || !pawn) { contact = {}; return oRoofSteer(move, edx, dt); }
    unsigned& flags = At<unsigned>(pawn, 0x41C);
    const bool bridge = contact.Bridge((flags & 0x10000) != 0, dt); // bUncontrolledSlide
    const float fallsFrom = At<float>(pawn, 0x72C);
    if (bridge) flags |= 0x10000;
    oRoofSteer(move, edx, dt);
    // Physics clears the flag itself. Nothing else may see a touch that was none, and a fall off the edge starts at the last real one.
    if (bridge && At<char*>(move, 0x3C) == pawn) { flags &= ~0x10000u; At<float>(pawn, 0x72C) = fallsFrom; }
}

bool InstallMoves() {
    bool ok = ub::HookFn(0x120B820, (void*)SwingStep, &oSwing, "\xD9\x86\x9C\x01\x00\x00", 6, "swing pendulum");
    ok &= ub::HookFn(0x120BA83, (void*)SwingEntry, &oEntry, "\xF3\x0F\x10\x86\x88\x00\x00\x00\xF3\x0F\x5E\x86\x3C\x01\x00\x00", 16, "swing entry");
    ok &= ub::HookFn(0x120BB64, (void*)SwingPivot, &oPivot, "\xF3\x0F\x10\x5C\x24\x24", 6, "swing pivot");
    ok &= ub::HookFn(0x120A45F, (void*)BalanceStep, &oBalance, "\xF3\x0F\x10\x4C\x24\x30\xF3\x0F\x59\xC1\xF3\x0F\x58\x44\x24\x10", 16, "balance force");
    ok &= ub::HookFn(0x120975C, (void*)ZipStep, &oZip, "\x0F\x28\xFB\x0F\x28\xD9", 6, "zipline projection");
    ok &= ub::HookFn(0x1230B90, (void*)HoverStep, &oHover, "\xF3\x0F\x10\x44\x24\x70", 6, "helicopter hover");
    hoverReady = ub::HookFn(0x1231079, (void*)FlightStep, &oFly, "\x8B\x8E\xE8\x00\x00\x00", 6, "helicopter displacement")
              && ub::HookFn(0x1230FE2, (void*)ApplyThrust, &oThrust, "\xF3\x0F\x10\x8E\x0C\x01\x00\x00", 8, "hover thrust")
              && ub::HookFn(0x1230A63, (void*)SaveAcceleration, &oSaveAcceleration, "\x0F\x28\xC8\xF3\x0F\x59\x8E\x0C\x01\x00\x00", 11, "hover damping");
    ok &= hoverReady;
    ok &= ub::HookFn(0x12315AC, (void*)TurnStep, &oTurn, "\xF3\x0F\x10\x44\x24\x70", 6, "helicopter turns");
    ok &= ub::HookFn(0x1208D70, (void*)RoofSteer, (void**)&oRoofSteer, "\xD9\x44\x24\x04\x83\xEC\x44", 7, "slope slide steering");
    return ok;
}
} // namespace
UB_MODULE(movesNative, "NativeMoves", InstallMoves, nullptr, nullptr, nullptr);
