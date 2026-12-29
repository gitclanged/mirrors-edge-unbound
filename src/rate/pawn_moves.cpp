// TdMove expressions that round a turn to an integer or multiply the remaining
// height by a frame-dependent fraction. The original move submits the sweep,
// updates the controller and bones, and sends arrival notifications.
#include "../core/core.h"
#include <cmath>

namespace pawn_moves {
using ub::At;
constexpr double H = ub::kStockDt;
struct Turn {
    double fraction, vectorFraction;
    int Add(int error, double gain, int control, double dt, int* velocityYaw = nullptr) {
        // Respect both stock truncations (including the stock dead zone).
        // At fixed input the unquantized error is affine until the next input.
        double stock = std::trunc(error * gain * H) + control * std::trunc(2000*H);
        double weight = -std::expm1(std::log1p(-gain*H) * (dt/H)) / (gain*H);
        double amount = fraction + stock*weight;
        int step = (int)std::trunc(amount);
        fraction = amount - step;
        if (velocityYaw) {
            // 011FDEE6 converts the velocity rotator back to a direction via
            // 004A0D70. Its sine table drops two more bits (yaw >> 2).
            // Account for that second quantizer independently of pawn yaw.
            int grid = ((*velocityYaw + (int)stock) & ~3) - (*velocityYaw & ~3);
            vectorFraction += grid * (dt/H);
            int rotation = 4*(int)std::trunc(vectorFraction/4);
            vectorFraction -= rotation;
            *velocityYaw += rotation - step; // stock adds step to both next
        }
        return step;
    }
};
struct Precise {
    int target, expected, span, sent;
    float remaining;
    double elapsed, duration;
    int Add(int yaw, int goal, float left, float dt) {
        if (goal != target || (int16_t)(yaw-expected) != 0 || left != remaining || duration == 0) {
            target = goal;
            span = (int16_t)(goal-yaw);
            sent = 0;
            duration = left;
            elapsed = 0;
        }
        elapsed += dt;
        remaining = left - dt;
        // At H, trunc(error / ticksLeft) gives k identical units per tick,
        // then k+1 once the remaining error reaches (k+1)*ticksLeft.
        double ticks = duration/H, now = elapsed/H;
        double k = std::floor(std::abs(span) / ticks);
        double change = std::ceil((k+1)*ticks - std::abs(span));
        double progress = k*now + (now > change ? now-change : 0);
        if (progress > std::abs(span)) progress = std::abs(span);
        int pos = (int)std::trunc(progress) * (span < 0 ? -1 : 1);
        int delta = pos - sent;
        sent = pos;
        expected = yaw + delta;
        return delta;
    }
};

// A fixed-size cache keyed by the move's UObject index. Entries own no
// engine references. Reset when a move restarts, is reused or is interrupted.
struct State {
    void *move, *pawn, *world;
    uint64_t name;
    unsigned tick;
    float active;
    Turn heading, bone;
    Precise precise;
};
unsigned tick;
DWORD threadId;
void PreTick(float) { ++tick; threadId = GetCurrentThreadId(); }
State* Current(void* m, float dt) {
    if (GetCurrentThreadId() != threadId || !(dt > 0 && dt <= 0.05f) || dt == (float)H) return nullptr;
    static State states[1024];
    State& s = states[At<unsigned>(m, 4) % _countof(states)];
    void* p = At<void*>(m, 0x3C);
    if (!p || (At<unsigned>(p, 0x3C) & 0x40) || (At<unsigned>(p, 0x40) & 0x1000000) ||
        (At<unsigned>(p, 0x44) & 0x100)) { s = {}; return nullptr; }
    void* world = At<void*>(p, 0x9C);
    uint64_t name = At<uint64_t>(p, 0x2C);
    float active = At<float>(m, 0x88);
    if (s.move != m || s.pawn != p || s.world != world || s.name != name ||
        tick-s.tick > 1 || active < s.active) {
        s = {};
        s.move = m;
        s.pawn = p;
        s.world = world;
        s.name = name;
    }
    s.tick = tick;
    s.active = active;
    return &s;
}
int __fastcall Heading(void* m, const float* dt, int stock, int* velocityYaw) {
    State* s = Current(m, *dt);
    if (!s) return stock;
    void* c = At<void*>(s->pawn, 0x1CC);
    if (!c) return stock;
    int error = (int16_t)(At<int>(c, 0xF8) - At<int>(s->pawn, 0xF8));
    int hint = At<uint8_t>(s->pawn, 0x505);
    return s->heading.Add(error, 0.2, hint == 1 ? -1 : hint == 2 ? 1 : 0, *dt, velocityYaw);
}
int __fastcall Bone(void* m, const float* dt, int stock, int error) {
    State* s = Current(m, *dt);
    return s ? s->bone.Add(error, 10, 0, *dt) : stock;
}
int __fastcall Rotation(void* m, const float* dt, int stock) {
    State* s = Current(m, *dt);
    if (!s) return stock;
    return s->precise.Add(At<int>(s->pawn, 0xF8), At<int>(m, 0xA8), At<float>(m, 0xA0), *dt);
}

// For upward precise jumps the stock remaining height is multiplied by
// (T-2H)/T. The product telescopes to r*(r-H)/(T*(T-H)), r = T-dt.
double UpwardSpeed(double height, double time, double dt) {
    if (time <= dt+H) return height/dt;
    return height * (2 + (H-dt)/(time-H)) / time;
}
void __fastcall Upward(void* stack, float* speed) {
    float dt = At<float>(stack, 0xB0), horizontal = At<float>(stack, 0x30), distance = At<float>(stack, 0x3C);
    if (dt > 0 && dt != (float)H && distance > 0 && horizontal > 0 && GetCurrentThreadId() == threadId)
        *speed = (float)UpwardSpeed(At<float>(stack, 0x20), distance/horizontal, dt);
}

// All sites have ESI = move and no live flags or x87 values. The integer
// sites follow cvttss2si, before applying the delta. H ticks retain that value.
void *oHeading, *oBone, *oRotation, *oUpward;
__declspec(naked) void HeadingSite() {
    __asm {
        lea edx, [esp + 34h]
        mov ecx, esi
        push eax                     // pawn
        lea eax, [esp + 20h]         // velocity yaw at original ESP + 1Ch
        push eax
        push edi
        call Heading
        mov edi, eax
        pop eax
        jmp [oHeading]
    }
}
__declspec(naked) void BoneSite() {
    __asm {
        push edx                     // pawn
        lea edx, [esp + 34h]
        push ecx                     // bone error
        push eax
        mov ecx, esi
        call Bone
        pop edx
        jmp [oBone]
    }
}
__declspec(naked) void RotationSite() {
    __asm {
        push edx                     // pawn
        push ecx                     // old yaw
        lea edx, [esp + 0B8h]
        mov ecx, esi
        push edi
        call Rotation
        mov edi, eax
        pop ecx
        pop edx
        xorps xmm0, xmm0
        jmp [oRotation]
    }
}
__declspec(naked) void UpwardSite() {
    __asm {
        mov ecx, esp
        sub esp, 8
        movss [esp], xmm0
        movss [esp + 4], xmm2        // remaining height, needed by the stock cap
        mov edx, esp
        call Upward
        movss xmm0, [esp]
        movss xmm2, [esp + 4]
        add esp, 8
        jmp [oUpward]
    }
}
bool Early() {
    bool ok = ub::HookFn(0x11FDEB5, (void*)HeadingSite, &oHeading,
        "\x01\x7C\x24\x1C\x01\xB8\xF8\x00\x00\x00", 10, "slide steering");
    ok &= ub::HookFn(0x11FDF73, (void*)BoneSite, &oBone, "\x25\xFF\xFF\x00\x00", 5, "slide bone");
    ok &= ub::HookFn(0x11FDB1F, (void*)RotationSite, &oRotation,
        "\x8D\x04\x39\x25\xFF\xFF\x00\x00", 8, "precise rotation");
    ok &= ub::HookFn(0x11FD415, (void*)UpwardSite, &oUpward,
        "\xF3\x0F\x11\x44\x24\x30", 6, "precise upward movement");
    return ok;
}
} // namespace pawn_moves
UB_MODULE(pawn_moves, "PawnMoves", pawn_moves::Early, nullptr, pawn_moves::PreTick, nullptr);
