// Frame-rate independent character turning, sway and crowd height smoothing.
//
// 1. Moving enemies (TdBotPawn_vf37C 0x1238760, ComputeAccel 0x1235300):
//    Stock accumulates ThisTick into SavedRotationTime (+0xD00) and only turns in fixed 1/300 s steps,
//    leaving 40% of 500 Hz frames (70% at 1000 Hz, 85% at 2000 Hz) with zero turn and raw goal acceleration.
//    Its sideways velocity damping (0.035 / 0.07) is also applied once per tick regardless of dt.
//    Here each tick is split into equal substeps of at most 1/300 s (at least one per frame) with continuous
//    heading and speed state, matching stock's 62 Hz rate (including the 0x4A0D70 4-unit sine table step) and
//    keeping DeltaRotation (+0xCF8) calibrated to 1/300 s so cornering slowdown stays identical at all rates.
//
// 2. LegRotation (0x12BB730), TdSkelControlLazySpring (0x1223210), TdSkelControlRandom (0x1223560):
//    Stock multiplies the integer angle gap by a linear dt share and truncates to whole rotation units, causing
//    legs and weapon/hand/camera sway to stall short of their target at high rates (and LazySpring's 1 unit/tick
//    floor speeds up linearly with FPS). Here all three use 62 Hz-matched exponentials and carry the dropped
//    fractional rotation unit per object (indexed by UObject index + outer + name, never dereferencing cached
//    pointers).
//
// 3. CrowdAgent height (0xFBFF7E in 0xFBEFD0):
//    Stock adds InterpZTranslation (+0x1F0, units per 62 Hz tick) once per tick. Scaling by min(dt, 0.033)*62
//    moves visible crowd agents smoothly every frame while src/rate/ai.cpp keeps their trace/awareness counters
//    at 62 Hz.
#include "../core/core.h"
#include <cmath>
#include <cstdint>

namespace turning {
using ub::At;
constexpr double H = ub::kStockDt;
constexpr double kTwoPi = 6.28318530717958647692;
constexpr float  kOne = 1.0f;
constexpr float  kStockHz = 62.0f;

inline int Wrap16(int a) { return (int)(int16_t)a; }

inline double Wrap16D(double a) {
    a = std::fmod(a, 65536.0);
    if (a >= 32768.0) a -= 65536.0;
    if (a < -32768.0) a += 65536.0;
    return a;
}

inline double MatchedAlpha(double a62, float dt) {
    if (!(a62 > 0.0) || !(dt > 0.0f)) return 0.0;
    if (a62 >= 1.0) return 1.0;
    if (dt == (float)H) return a62;
    return -std::expm1(std::log1p(-a62) * ((double)dt / H));
}

// Per-object state keyed by UObject::ObjectInternalInteger (+0x04), verified by pointer, Outer (+0x28), and
// FName (+0x2C). Cached object pointers are never dereferenced.
unsigned g_tick;
void PreTick(float) { ++g_tick; }

struct BotState {
    void *obj, *outer;
    uint64_t name;
    unsigned tick;
    double yawF;
    double speedF;
    float lastDir[3];
    int lastSpeed;
    bool valid;
};

struct AngleState {
    void *obj, *outer;
    uint64_t name;
    double frac;
    int lastVal;
    bool valid;
};

static BotState   g_bots[256];
static AngleState g_legs[256];
static AngleState g_springs[512];
static AngleState g_randoms[256];

template <int N>
AngleState& GetAngle(AngleState (&table)[N], void* obj, int curVal) {
    AngleState& s = table[At<unsigned>(obj, 4) % N];
    void* outer = At<void*>(obj, 0x28);
    uint64_t name = At<uint64_t>(obj, 0x2C);
    if (s.obj != obj || s.outer != outer || s.name != name || !s.valid || s.lastVal != curVal) {
        s = { obj, outer, name, 0.0, curVal, true };
    }
    return s;
}

template <int N>
void InvalidateAngle(AngleState (&table)[N], void* obj) {
    AngleState& s = table[At<unsigned>(obj, 4) % N];
    if (s.obj == obj) s.valid = false;
}

BotState& GetBot(void* p) {
    BotState& s = g_bots[At<unsigned>(p, 4) % _countof(g_bots)];
    void* outer = At<void*>(p, 0x28);
    uint64_t name = At<uint64_t>(p, 0x2C);
    float dx = At<float>(p, 0xD30), dy = At<float>(p, 0xD34);
    int curSpeed = At<int>(p, 0xD40);
    bool stale = s.obj != p || s.outer != outer || s.name != name || !s.valid || (g_tick && g_tick - s.tick > 1);
    if (stale) {
        s = {};
        s.obj = p;
        s.outer = outer;
        s.name = name;
        s.valid = true;
        s.yawF = Wrap16D(std::atan2((double)dy, (double)dx) * (65536.0 / kTwoPi));
        s.speedF = (double)curSpeed;
    } else {
        if (s.lastDir[0] != dx || s.lastDir[1] != dy) {
            s.yawF = Wrap16D(std::atan2((double)dy, (double)dx) * (65536.0 / kTwoPi));
        }
        if (s.lastSpeed != curSpeed) {
            s.speedF = (double)curSpeed;
        }
    }
    s.tick = g_tick;
    return s;
}

// ---- 1. Moving enemy turning (0x1238C41) and sideways damping (0x1235300)

int __fastcall BotTurn(void* p, int targetYaw, int* newRot, float* outDir) {
    float dt = At<float>(p, 0xCFC);
    int diffMaxDeg = At<int>(p, 0xD5C);
    int accelDiff  = At<int>(p, 0xD6C);
    if (!(dt > 0.0f) || dt == (float)H || dt > 0.1f || diffMaxDeg <= 0 || accelDiff <= 0) {
        BotState& s = g_bots[At<unsigned>(p, 4) % _countof(g_bots)];
        if (s.obj == p) s.valid = false;
        return 0;
    }

    int maxSpeed     = At<int>(p, 0xD60);
    int maxAccel     = At<int>(p, 0xD64);
    int minAccel     = At<int>(p, 0xD68);
    int turnFriction = At<int>(p, 0xD70);

    BotState& st = GetBot(p);

    // Drain any residual SavedRotationTime (e.g. after a 62 Hz frame) so no turning time is dropped.
    double saved = (double)At<float>(p, 0xD00);
    if (!(saved > 0.0 && saved < 0.05)) saved = 0.0;
    double total = (double)dt + saved;
    At<float>(p, 0xD00) = 0.0f;

    int n = (int)std::ceil(total * 300.0 - 1e-6);
    if (n < 1) n = 1;
    if (n > 32) n = 32;
    double step = total / (double)n;

    int maxDiff = (int)std::lrint((float)diffMaxDeg * 182.04445f);
    double moved300 = 0.0;
    int tgtNorm = Wrap16(targetYaw);

    for (int i = 0; i < n; ++i) {
        double diff = Wrap16D((double)tgtNorm - st.yawF);
        double targetSpeed = 0.0;
        if (maxDiff > 0) {
            double r = diff / (double)maxDiff;
            double sq = r * r;
            if (sq > 1.0) sq = 1.0;
            else if (sq < 0.1) sq = 0.1;
            double mag = (double)maxSpeed * sq;
            targetSpeed = diff < 0.0 ? -std::rint(mag) : std::rint(mag);
            if (std::abs(diff) > (double)maxDiff) {
                double extra = diff > 0.0 ? (diff - (double)maxDiff) : (diff + (double)maxDiff);
                double r2 = extra / ((double)(diffMaxDeg * 2) * 182.04445);
                double sq2 = r2 * r2;
                if (sq2 > 1.0) sq2 = 1.0;
                double mag2 = (double)maxSpeed * sq2 * 2.0;
                targetSpeed += diff < 0.0 ? -std::rint(mag2) : std::rint(mag2);
            }
        }

        double sd = targetSpeed - st.speedF;
        double frac = std::abs(sd) / (double)accelDiff;
        if (frac > 1.0) frac = 1.0;
        double accel = (double)(maxAccel - minAccel) * frac + (double)minAccel;
        double dv = accel * step;
        bool opp = (st.speedF < 0.0 && targetSpeed > 0.0) || (st.speedF > 0.0 && targetSpeed < 0.0);

        if (std::abs(sd) <= dv) {
            st.speedF = targetSpeed;
        } else if (opp && std::abs(st.speedF) > dv) {
            // Exact sub-step solution of stock's s' = 0.97 * (s + signedAccel / 300).
            double k = 300.0 * step;
            double qk = std::pow(0.97, k);
            double sa = sd < 0.0 ? -accel : accel;
            st.speedF = st.speedF * qk + sa * (1.0 / 300.0) * 0.97 * (-std::expm1(std::log(0.97) * k)) / 0.03;
        } else {
            st.speedF += sd < 0.0 ? -dv : dv;
            if ((st.speedF < 0.0 && targetSpeed > 0.0) || (st.speedF > 0.0 && targetSpeed < 0.0)) {
                st.speedF *= std::pow(0.97, 300.0 * step);
            }
        }

        // Stock calls 0x1172060 -> 0x4A0D70 whose sine table floors yaw to multiples of 4 (sar 2) each 1/300 s step.
        // Scale that effective 1/300 s step by time so all rates match 62 Hz while turning smoothly every frame.
        int d300 = (int)std::lrint(st.speedF / 300.0);
        int eff300 = d300 & ~3;
        double delta = (double)eff300 * (300.0 * step);
        if (std::abs(diff) <= std::abs(delta) && (diff == 0.0 || (delta > 0.0) == (diff > 0.0))) {
            st.yawF = (double)tgtNorm;
            moved300 = diff;
        } else {
            st.yawF = Wrap16D(st.yawF + delta);
            moved300 = (double)d300;
        }
    }

    int finalSpeed = (int)std::lrint(st.speedF);
    At<int>(p, 0xD40) = finalSpeed;
    At<int>(p, 0xCF8) = turnFriction * (int)std::lrint(moved300);

    double rad = st.yawF * (kTwoPi / 65536.0);
    float dx = (float)std::cos(rad), dy = (float)std::sin(rad);
    At<float>(p, 0xD30) = dx;
    At<float>(p, 0xD34) = dy;
    At<float>(p, 0xD38) = 0.0f;
    outDir[0] = dx;
    outDir[1] = dy;
    outDir[2] = 0.0f;

    int outYaw = Wrap16((int)std::lrint(st.yawF));
    newRot[0] = 0;
    newRot[1] = outYaw;
    newRot[2] = 0;

    st.lastDir[0] = dx;
    st.lastDir[1] = dy;
    st.lastDir[2] = 0.0f;
    st.lastSpeed = finalSpeed;
    return 1;
}

static const uintptr_t kBotTurnDone = 0x1238CDF;
void* oBotTurn;
__declspec(naked) void BotTurnSite() {
    __asm {
        lea eax, [esp + 10h]
        push eax
        lea eax, [esp + 20h]
        push eax
        mov edx, [esp + 38h]
        mov ecx, esi
        call BotTurn
        test eax, eax
        jz fallback
        mov ebx, [esp + 1Ch]
        mov ebp, [esp + 20h]
        mov edi, [esp + 24h]
        jmp dword ptr [kBotTurnDone]
    fallback:
        jmp dword ptr [oBotTurn]
    }
}

using ComputeAccelFn = void(__fastcall*)(void*, void*, const float*);
ComputeAccelFn oComputeAccel;
float g_side035 = 0.035f, g_side070 = 0.07f;

// Walking physics updates perpendicular velocity by (1 - 0.8*dt - k). Match stock's 62 Hz factor over time.
inline float SidewaysFactor(double kStock, float dt) {
    if (!(dt > 0.0f) || dt == (float)H) return (float)kStock;
    double base = 1.0 - 0.8 * H - kStock;
    double k = 1.0 - 0.8 * (double)dt - std::pow(base, (double)dt / H);
    if (k < 0.0) k = 0.0;
    if (k > 1.0) k = 1.0;
    return (float)k;
}

void __fastcall HookComputeAccel(void* p, void* edx, const float* dir) {
    float dt = At<float>(p, 0xCFC);
    g_side035 = SidewaysFactor(0.035, dt);
    g_side070 = SidewaysFactor(0.07, dt);
    oComputeAccel(p, edx, dir);
}

// ---- 2a. LegRotation (0x12BB979 inside 0x12BB730)

int __fastcall StepLeg(void* p, int targetYaw, float scaleDt, float dt) {
    if (!(dt > 0.0f)) return 0;
    int cur = At<int>(p, 0x548);
    AngleState& s = GetAngle(g_legs, p, cur);
    double a62 = 8.0 * (double)scaleDt * (H / (double)dt);
    double alpha = MatchedAlpha(a62, dt);
    int tgtNorm = Wrap16(targetYaw);
    double curF = (double)Wrap16(cur) + s.frac;
    double diff = Wrap16D((double)tgtNorm - curF);
    double nextF = std::abs(diff) < 1e-4 ? (double)tgtNorm : Wrap16D(curF + diff * alpha);
    int next = Wrap16((int)std::lrint(nextF));
    s.frac = Wrap16D(nextF - (double)next);
    s.lastVal = next;
    At<int>(p, 0x548) = next;
    return 1;
}

static const uintptr_t kLegRotDone = 0x12BB9CA;
void* oLegRot;
__declspec(naked) void LegRotSite() {
    __asm {
        push ecx
        sub esp, 4
        movss [esp], xmm0
        mov eax, [esp + 3Ch]
        push eax
        push dword ptr [esp + 4]
        mov edx, [esp + 12]
        mov ecx, esi
        call StepLeg
        test eax, eax
        jz fallback
        add esp, 8
        jmp dword ptr [kLegRotDone]
    fallback:
        movss xmm0, [esp]
        movss xmm2, dword ptr [kOne]
        add esp, 4
        pop ecx
        jmp dword ptr [oLegRot]
    }
}

// ---- 2b. TdSkelControlLazySpring (0x122337E inside 0x1223210)

int __fastcall StepLazy(void* ctrl, int target, float effDt, float interpTime) {
    if (!(effDt > 0.0f) || !(interpTime > 0.0f) || effDt == (float)H) {
        InvalidateAngle(g_springs, ctrl);
        return 0;
    }
    int cur = At<int>(ctrl, 0xE8);
    AngleState& s = GetAngle(g_springs, ctrl, cur);
    double a62 = H / (double)interpTime;
    double alpha = MatchedAlpha(a62, effDt);
    int tgtNorm = Wrap16(target);
    double curF = (double)Wrap16(cur) + s.frac;
    double diff = Wrap16D((double)tgtNorm - curF);
    double adiff = std::abs(diff);
    // Stock enforces a minimum step of 1 unit per tick; express that as 62 units/s (effDt / H per tick).
    double step = std::fmax(adiff * alpha, (double)effDt / H);
    double nextF = step >= adiff ? (double)tgtNorm : Wrap16D(curF + std::copysign(step, diff));
    int next = Wrap16((int)std::lrint(nextF));
    s.frac = Wrap16D(nextF - (double)next);
    s.lastVal = next;
    At<int>(ctrl, 0xE8) = next;
    return 1;
}

static const uintptr_t kLazyDone = 0x122340A;
void* oLazySpring;
__declspec(naked) void LazySpringSite() {
    __asm {
        sub esp, 4
        movss [esp], xmm0
        push dword ptr [esp + 14h]
        push dword ptr [esp + 4]
        mov edx, edi
        mov ecx, esi
        call StepLazy
        test eax, eax
        jz fallback
        add esp, 4
        movss xmm3, dword ptr [kOne]
        xorps xmm4, xmm4
        jmp dword ptr [kLazyDone]
    fallback:
        movss xmm0, [esp]
        add esp, 4
        jmp dword ptr [oLazySpring]
    }
}

// ---- 2c. TdSkelControlRandom (0x12236BB inside 0x1223560)

int __fastcall StepRandom(void* ctrl, int* outAngle, float dt) {
    if (!(dt > 0.0f)) return 0;
    int cur = At<int>(ctrl, 0xE8);
    int target = At<int>(ctrl, 0xEC);
    float rateMul = At<float>(ctrl, 0xD4);
    AngleState& s = GetAngle(g_randoms, ctrl, cur);
    double a62 = (double)rateMul * 30.0 * H;
    double alpha = MatchedAlpha(a62, dt);
    int tgtNorm = Wrap16(target);
    double curF = (double)Wrap16(cur) + s.frac;
    double diff = Wrap16D((double)tgtNorm - curF);
    double nextF = (alpha > 0.0 && std::abs(diff) < 1e-4) ? (double)tgtNorm : Wrap16D(curF + diff * alpha);
    int next = Wrap16((int)std::lrint(nextF));
    s.frac = Wrap16D(nextF - (double)next);
    s.lastVal = next;
    *outAngle = next;
    return 1;
}

static const uintptr_t kRandomDone = 0x122371F;
void* oRandomSway;
__declspec(naked) void RandomSwaySite() {
    __asm {
        sub esp, 4
        mov edx, esp
        push dword ptr [esp + 10h]
        mov ecx, esi
        call StepRandom
        test eax, eax
        jz fallback
        pop eax
        jmp dword ptr [kRandomDone]
    fallback:
        add esp, 4
        jmp dword ptr [oRandomSway]
    }
}

// ---- 3. CrowdAgent height smoothing (0xFBFF7E inside 0xFBEFD0)
// [esp+10Ch] is already clamped to <= 0.033f at function entry (0xFBF001..0xFBF01F).
// float(1/62) * 62.0f == 1.0f bit-for-bit, so 62 Hz is unchanged.
static const uintptr_t kCrowdZDone = 0xFBFF86;
void* oCrowdZ;
__declspec(naked) void CrowdZSite() {
    __asm {
        movss xmm0, dword ptr [esp + 10Ch]
        mulss xmm0, dword ptr [kStockHz]
        mulss xmm0, dword ptr [esi + 1F0h]
        jmp dword ptr [kCrowdZDone]
    }
}

bool Early() {
    if (!ub::CfgBool("Rate", "SmoothTurning", true)) {
        ub::Log("turning: off in settings");
        return true;
    }
    bool ok = true;
    ok &= ub::HookFn(0x1238C41, (void*)BotTurnSite, &oBotTurn,
        "\xF3\x0F\x10\x86\x00\x0D\x00\x00", 8, "bot turning loop");
    bool okAccel = ub::HookFn(0x1235300, (void*)HookComputeAccel, (void**)&oComputeAccel,
        "\xF3\x0F\x10\x35\x98\x4A\xA9\x01", 8, "bot sideways accel");
    ok &= okAccel;
    if (okAccel) {
        const float* p035 = &g_side035;
        const float* p070 = &g_side070;
        ok &= ub::PatchBytes(0x12354F0, &p035, "\x54\x52\xD0\x01", 4, "bot sideways momentum factor");
        ok &= ub::PatchBytes(0x12354FB, &p070, "\x50\x52\xD0\x01", 4, "bot sideways default factor");
    }
    ok &= ub::HookFn(0x12BB979, (void*)LegRotSite, &oLegRot,
        "\x8B\x96\x48\x05\x00\x00", 6, "leg rotation");
    ok &= ub::HookFn(0x122337E, (void*)LazySpringSite, &oLazySpring,
        "\x8B\xC7\x2B\x86\xE8\x00\x00\x00", 8, "lazy spring sway");
    ok &= ub::HookFn(0x12236BB, (void*)RandomSwaySite, &oRandomSway,
        "\x8B\x8E\xE8\x00\x00\x00", 6, "random sway");
    ok &= ub::HookFn(0xFBFF7E, (void*)CrowdZSite, &oCrowdZ,
        "\xF3\x0F\x10\x86\xF0\x01\x00\x00", 8, "crowd height step");
    return ok;
}
} // namespace turning
UB_MODULE(turning, "Turning", turning::Early, nullptr, turning::PreTick, nullptr);
