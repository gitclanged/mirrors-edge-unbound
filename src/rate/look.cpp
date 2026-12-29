// Player view, look constraints, auto-lock-on, face rotation, and idle timer rate fixes.
//
// Script hooks (installed at engineReady via ub::HookScript) covering audit findings M-01..M-04,
// M-06, M-07, M-09, M-10, PM2-01..PM2-05 (and the LookAt Euler curve part of PM2-07):
//   * UpdateMeleeAutoLockOn (M-01, M-02, PM2-01): exact 62 Hz contraction + fractional carry for lock-on
//     and soft-lock breakaway.
//   * ConstrainAxis & TdMove_Walking.CheckForCameraCollision (M-03, M-07, PM2-05): exact 62 Hz pullback
//     (and closed-loop walking camera collision pullback) + fractional carry for pullback and outer-40% dampening.
//   * TdMove_GrabJump.UpdateViewRotation (M-04): time-scaled angular-rate yaw suppression threshold.
//   * TdMove.UpdateViewRotation (M-06, PM2-07): exact 62 Hz LookAt exponential factor (interp.cpp handles rounding).
//   * TdPawn.FaceRotation (M-09): fractional carry for FaceRotationTimeLeft yaw blend.
//   * TdMove_Climb.PostConstrainCamera (M-10): fractional carry for half-pitch transfer to yaw.
//   * DeltaRot.Yaw/Pitch != 0 gates (PM2-03): pre-truncation stick rate check across LedgeWalk, SoftLanding,
//     ZipLine, Walking, Grab, and 180TurnInAir.
//   * TdMove_Walking idle timer spam & TdMove.SetMoveTimer (PM2-02): deduplicate TimerFunctions and throttle
//     continuous-activity OnIdleTimer resets to a fixed time cadence.
//   * TdMove_WallRun.CanDoMove (PM2-04): segment proximity check when a low-rate step tunnels past 30 uu.
#include "../core/script.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

// ---- engine value types & pure math helpers (unit-tested in tests/look_test.cpp)
struct Vec3 { float x, y, z; };
struct Rot3 { int pitch, yaw, roll; };
struct FName {
    int32_t index, number;
    bool operator==(const FName& o) const { return index == o.index && number == o.number; }
};
struct TArrayName { FName* data; int32_t num; int32_t max; };

constexpr double kPi = 3.14159265358979323846;
constexpr double kRadToUU = 32768.0 / kPi;
constexpr double kIdleResetInterval = 0.25;

inline int Wrap(int a) { return (int16_t)a; }

// Exact per-step fraction matching stock 62 Hz contraction `stockFrac` over arbitrary `dt`.
inline double ExpFraction(double stockFrac, double dt) {
    if (!(stockFrac > 0.0) || !(dt > 0.0)) return 0.0;
    if (stockFrac >= 1.0) return 1.0;
    return -std::expm1(std::log1p(-stockFrac) * (dt / ub::kStockDt));
}

// M-01 / PM2-01: Compounding RLerp lock-on step with midpoint-shifted 62 Hz matching and virtual-yaw carry.
inline int StepAutoLockYaw(int ctrlYaw, int focusYaw, float prevInterp, float dt, float& outNewInterp, double& rem) {
    float nextInterp = prevInterp + 2.0f * dt;
    if (nextInterp > 1.0f) nextInterp = 1.0f;
    outNewInterp = nextInterp;
    int yawErr = Wrap(focusYaw - ctrlYaw);
    if (nextInterp >= 1.0f) {
        rem = 0.0;
        return yawErr;
    }
    double pEff = (double)prevInterp + (double)dt + ub::kStockDt;
    if (pEff >= 1.0) {
        rem = 0.0;
        return yawErr;
    }
    if (rem != 0.0 && (double)yawErr * rem < 0.0) rem = 0.0;
    double alpha = ExpFraction(pEff, dt);
    double stepF = rem + ((double)yawErr - rem) * alpha;
    int stepI = (int)std::trunc(stepF);
    rem = stepF - (double)stepI;
    return stepI;
}

// M-02: Soft-lock breakaway scale and integer scaling with fractional carry.
inline double SoftLockBreakScale(double absToTargetDelta, float cutoffAngle, float softLockStrength) {
    if (!(cutoffAngle > 0.0f)) return 1.0;
    double s = std::pow(absToTargetDelta / (double)cutoffAngle, (double)softLockStrength);
    if (s < 0.1) s = 0.1;
    if (s > 1.0) s = 1.0;
    return s;
}

inline int ScaleWithCarry(int delta, double scale, double& rem) {
    if (delta == 0) return 0;
    if ((double)delta * rem < 0.0) rem = 0.0;
    double v = (double)delta * scale + rem;
    int i = (int)std::trunc(v);
    rem = v - (double)i;
    return i;
}

// M-03, M-07, PM2-05: ConstrainAxis pullback & outer-40% dampening with per-axis carry.
struct AxisCarry { double pullRem = 0.0, dampRem = 0.0; };

inline double ConstrainPullAlpha(double interpSpeed) {
    constexpr double kStockS = ub::kStockDt / 0.2;
    if (!(interpSpeed > 0.0)) return 0.0;
    return ExpFraction(kStockS, interpSpeed * 0.2);
}

inline double WalkCamPullAlpha(double interpSpeed, double hitTime) {
    constexpr double kStockS = ub::kStockDt / 0.2;
    if (!(interpSpeed > 0.0)) return 0.0;
    double oneMinusH = 1.0 - hitTime;
    if (oneMinusH <= 1e-6) return interpSpeed;
    double closedAlpha = ExpFraction(oneMinusH * kStockS, interpSpeed * 0.2);
    return closedAlpha / oneMinusH;
}

inline void ConstrainAxisStep(int angle, int minAngle, int maxAngle, double interpSpeed, int& deltaAngle,
                              AxisCarry& st, bool walkCamClosedLoop = false, double walkCamHitTime = 0.0) {
    int targetAngle = angle + deltaAngle;
    if (angle < minAngle) {
        st.dampRem = 0.0;
        double alpha = walkCamClosedLoop ? WalkCamPullAlpha(interpSpeed, walkCamHitTime)
                                         : ConstrainPullAlpha(interpSpeed);
        int err = minAngle - angle;
        if (st.pullRem < 0.0) st.pullRem = 0.0;
        double remCoeff = walkCamClosedLoop ? (1.0 - walkCamHitTime) : 1.0;
        double stepF = st.pullRem + ((double)err - st.pullRem * remCoeff) * alpha;
        if ((double)deltaAngle >= stepF) {
            st.pullRem = 0.0;
        } else {
            int stepI = (int)std::trunc(stepF);
            st.pullRem = (alpha >= 1.0 && !walkCamClosedLoop) ? 0.0 : (stepF - (double)stepI);
            if (stepI > deltaAngle) deltaAngle = stepI;
        }
    } else if (angle > maxAngle) {
        st.dampRem = 0.0;
        double alpha = ConstrainPullAlpha(interpSpeed);
        int err = maxAngle - angle;
        if (st.pullRem > 0.0) st.pullRem = 0.0;
        double stepF = st.pullRem + ((double)err - st.pullRem) * alpha;
        if ((double)deltaAngle <= stepF) {
            st.pullRem = 0.0;
        } else {
            int stepI = (int)std::trunc(stepF);
            st.pullRem = (alpha >= 1.0) ? 0.0 : (stepF - (double)stepI);
            if (stepI < deltaAngle) deltaAngle = stepI;
        }
    } else {
        st.pullRem = 0.0;
        if (targetAngle < minAngle) deltaAngle -= (targetAngle - minAngle);
        else if (targetAngle > maxAngle) deltaAngle -= (targetAngle - maxAngle);
        targetAngle = angle + deltaAngle;
        if (minAngle != 0 && (double)targetAngle < (double)minAngle * 0.6) {
            double damp = std::fabs((double)(minAngle - angle) / ((double)minAngle * 0.4));
            if (deltaAngle < 0 && damp < 1.0) {
                if (st.dampRem > 0.0) st.dampRem = 0.0;
                double scaled = (double)deltaAngle * damp + st.dampRem;
                int newDelta = (int)std::trunc(scaled);
                st.dampRem = scaled - (double)newDelta;
                if (newDelta > deltaAngle) deltaAngle = newDelta;
            } else if (deltaAngle > 0) {
                st.dampRem = 0.0;
            }
        } else if (maxAngle != 0 && (double)targetAngle > (double)maxAngle * 0.6) {
            double damp = std::fabs((double)(maxAngle - angle) / ((double)maxAngle * 0.4));
            if (deltaAngle > 0 && damp < 1.0) {
                if (st.dampRem < 0.0) st.dampRem = 0.0;
                double scaled = (double)deltaAngle * damp + st.dampRem;
                int newDelta = (int)std::trunc(scaled);
                st.dampRem = scaled - (double)newDelta;
                if (newDelta < deltaAngle) deltaAngle = newDelta;
            } else if (deltaAngle < 0) {
                st.dampRem = 0.0;
            }
        } else {
            st.dampRem = 0.0;
        }
    }
}

// M-04: Time-scaled yaw suppression check for TdMove_GrabJump.UpdateViewRotation.
// At dt = 1/62, floatYaw >= 301 is exact equivalence for int(floatYaw) > 300.
inline bool GrabJumpShouldSuppressYaw(float moveActiveTime, int deltaJumpYaw, int deltaRotYaw,
                                      bool haveFloatYaw, double floatYaw, float dt) {
    if (!(moveActiveTime < 0.05f) || !(dt > 0.0f)) return false;
    double scale = (double)dt / ub::kStockDt;
    if (haveFloatYaw) {
        double thresh = 301.0 * scale;
        return (floatYaw >= thresh && deltaJumpYaw >= 27000) ||
               (floatYaw <= -thresh && deltaJumpYaw <= -27000);
    }
    double thresh = 300.0 * scale;
    return ((double)deltaRotYaw > thresh && deltaJumpYaw >= 27000) ||
           ((double)deltaRotYaw < -thresh && deltaJumpYaw <= -27000);
}

// M-06 / PM2-07: Effective LookAtTargetInterpolationTime so stock FMin(1, dt/T_eff) equals ExpFraction(kStockDt/T, dt).
inline float EffectiveLookAtTime(float interpTime, float dt) {
    if (!(interpTime > 0.0f) || !(dt > 0.0f)) return interpTime;
    double a0 = ub::kStockDt / (double)interpTime;
    if (a0 >= 1.0) return dt * 0.5f;
    double alpha = ExpFraction(a0, dt);
    if (!(alpha > 0.0)) return interpTime;
    return (float)((double)dt / alpha);
}

// M-09: Linear yaw blend over FaceRotationTimeLeft with continuous virtual-yaw carry.
inline int StepFaceRotationYaw(int curYaw, int targetYaw, float timeLeft, float dt, double& rem) {
    int rotDelta = Wrap(targetYaw - curYaw);
    if (!(timeLeft > 0.0f) || !(dt > 0.0f)) { rem = 0.0; return 0; }
    if (dt >= timeLeft) {
        rem = 0.0;
        return rotDelta;
    }
    double frac = (double)dt / (double)timeLeft;
    double stepF = rem + ((double)rotDelta - rem) * frac;
    int stepI = (int)std::trunc(stepF);
    rem = stepF - (double)stepI;
    return stepI;
}

// M-10: Half-pitch transfer to yaw on ladders/pipes with fractional carry.
inline int CarryHalfPitch(int constrainPitch, double& rem) {
    if (constrainPitch >= 0) { rem = 0.0; return 0; }
    double v = (double)constrainPitch * 0.5 + rem;
    int i = (int)std::trunc(v);
    rem = v - (double)i;
    return i;
}

// PM2-03: Pre-truncation stick rate matching stock 62 Hz 1 UU/tick threshold.
inline float CalcRotSpeedMod(int ctrlPitch, int pawnPitch) {
    int diff = Wrap(ctrlPitch - pawnPitch);
    int k = std::min(1, (int)(std::fabs((double)diff / 16384.0) + 0.3));
    return std::max(0.4f, 1.0f - (float)k);
}

inline bool HasRateLookInput(float axisVal, float mod, float dt) {
    if (!(dt > 0.0f)) return false;
    return std::fabs((double)axisVal * (double)mod) >= (double)dt / ub::kStockDt;
}

// PM2-02: Time-based throttle for TdMove_Walking.UpdateViewRotation idle resets.
inline bool ShouldRunWalkingIdleReset(bool active, bool playingIdle, float dt, double& accum) {
    if (!active) {
        accum = kIdleResetInterval;
        return false;
    }
    if (playingIdle) {
        accum = 0.0;
        return true;
    }
    accum += (double)dt;
    if (accum >= kIdleResetInterval) {
        accum -= kIdleResetInterval;
        if (accum >= kIdleResetInterval) accum = 0.0;
        return true;
    }
    return false;
}

// PM2-04: Low-FPS tunneling check for TdMove_WallRun.CanDoMove's 30 uu LastJumpLocation sphere.
inline double DistPointToSegment(Vec3 p, Vec3 a, Vec3 b) {
    double abx = (double)b.x - a.x, aby = (double)b.y - a.y, abz = (double)b.z - a.z;
    double apx = (double)p.x - a.x, apy = (double)p.y - a.y, apz = (double)p.z - a.z;
    double ab2 = abx * abx + aby * aby + abz * abz;
    double t = (ab2 > 1e-12) ? (apx * abx + apy * aby + apz * abz) / ab2 : 0.0;
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    double dx = apx - abx * t, dy = apy - aby * t, dz = apz - abz * t;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline bool WallRunTunneledPastJumpSphere(Vec3 loc, Vec3 vel, Vec3 lastJumpLoc, float dt) {
    if (!(dt > (float)(ub::kStockDt + 1e-6))) return false;
    double dx = (double)loc.x - lastJumpLoc.x, dy = (double)loc.y - lastJumpLoc.y, dz = (double)loc.z - lastJumpLoc.z;
    if (dx * dx + dy * dy + dz * dz < 30.0 * 30.0) return false;
    Vec3 prev = { loc.x - vel.x * dt, loc.y - vel.y * dt, loc.z - vel.z * dt };
    return DistPointToSegment(lastJumpLoc, prev, loc) < 30.0;
}

// ---- UE3 script reflection helpers (offsets resolved once at engineReady)
// Verified in MirrorsEdge.exe:
//   UField::Next = +0x40, UStruct::Children = +0x4C, UProperty::PropertyFlags = +0x4C,
//   UProperty::Offset = +0x64, UBoolProperty::BitMask = +0x84, FFrame::OutParms = +0x18.
struct OutParmRec { void* prop; uint8_t* addr; OutParmRec* next; };
struct OutParmInfo { void* prop = nullptr; int offset = -1; int count = 0; };
struct BoolField { int off = -1; uint32_t mask = 0; };

inline BoolField FindBool(const char* path) {
    void* p = ub::FindObject("BoolProperty", path);
    if (!p) return {};
    return { ub::At<int>(p, 0x64), ub::At<uint32_t>(p, 0x84) };
}
inline bool ValidBool(const BoolField& b) { return b.off >= 0 && b.mask != 0; }
inline bool GetBool(const void* obj, const BoolField& b) { return (ub::At<uint32_t>(obj, b.off) & b.mask) != 0; }
inline void SetBool(void* obj, const BoolField& b, bool v) {
    uint32_t& w = ub::At<uint32_t>(obj, b.off);
    if (v) w |= b.mask; else w &= ~b.mask;
}

// Resolve an `out` parameter UProperty* and total out-param count for a UFunction.
// CallFunction (0x114a951) and ProcessEvent (0x114acfd) allocate OutParmRec via _alloca without
// null-terminating the last node's `next` pointer, so we bound traversal strictly by `count`.
inline OutParmInfo FindOutParm(void* fn, const char* name) {
    OutParmInfo info;
    if (!fn) return info;
    info.offset = ub::FieldOffset(fn, name);
    if (info.offset < 0) return info;
    for (void* c = ub::At<void*>(fn, 0x4C); c; c = ub::At<void*>(c, 0x40)) {
        uint32_t flags = ub::At<uint32_t>(c, 0x4C);
        if ((flags & 0x480u) == 0x80u && (flags & 0x100u) != 0) {
            ++info.count;
            if (ub::At<int>(c, 0x64) == info.offset) info.prop = c;
        }
    }
    return info;
}
inline bool ValidOut(const OutParmInfo& o) { return o.prop != nullptr && o.offset >= 0 && o.count > 0; }

template <class T>
inline T* OutParmPtr(ub::Frame& f, const OutParmInfo& info) {
    auto* rec = ub::At<OutParmRec*>(&f, 0x18);
    for (int i = 0; i < info.count && rec; ++i) {
        if (rec->prop == info.prop) return (T*)rec->addr;
        if (i + 1 < info.count) rec = rec->next;
    }
    return (T*)(f.locals + info.offset);
}

// ---- resolved classes, fields, and function parameter layouts
void* g_clsTdPC = nullptr;

// Actor / Pawn / PlayerController / PlayerInput / WorldInfo
int g_offActorLoc = -1, g_offActorRot = -1, g_offActorVel = -1, g_offActorWorldInfo = -1;
int g_offPawnCtrl = -1;
int g_offPCInput = -1;
int g_offPIRawJoyRight = -1, g_offPIRawJoyLookRight = -1, g_offPIaTurn = -1, g_offPIaLookUp = -1;
int g_offWIDeltaSec = -1;

// TdPlayerController
int g_offPCTargetPawn = -1, g_offPCTargetInterp = -1, g_offPCCutoffAngle = -1;
BoolField g_bPCRightStickDeadZone;

// TdPawn
int g_offPawnMoveState = -1, g_offPawnSoftLock = -1, g_offPawnFaceRotLeft = -1;
int g_offPawnWalkState = -1, g_offPawnAgainstWall = -1, g_offPawnLastJumpLoc = -1;

// TdMove & subclasses
int g_offMovePawnOwner = -1, g_offMoveActiveTime = -1;
int g_offMoveLookAtInterpTime = -1, g_offMoveLookAtDur = -1;
int g_offMoveMinLook = -1, g_offMoveTimerFunctions = -1;
BoolField g_bMoveConstrainLook, g_bMoveLookAtLoc, g_bMoveLookAtAngle;

int g_offGrabJumpDeltaYaw = -1;
int g_offGrabFoldedType = -1;
BoolField g_bGrabVertigo;
BoolField g_bZipLookAssist;
BoolField g_bWalkPlayingIdle;

// Per-function parameter layouts
struct FnLockOn { int tdPC = -1, dt = -1, viewRot = -1; OutParmInfo outDelta; } g_fnLockOn;
struct FnConstrain { int angle = -1, minA = -1, maxA = -1, speed = -1; OutParmInfo delta; } g_fnConstrain;
struct FnUpdateView { int dt = -1; OutParmInfo outRot, deltaRot; };
FnUpdateView g_fnMoveUV, g_fnGrabJumpUV, g_fnLedgeUV, g_fnSoftLandUV, g_fn180AirUV, g_fnZipUV, g_fnGrabUV, g_fnWalkUV;
struct FnWalkCam { int camRot = -1; } g_fnWalkCam;
struct FnFaceRot { int newRot = -1, dt = -1; } g_fnFaceRot;
struct FnPostConstrain { int amount = -1; OutParmInfo deltaRot; } g_fnPostConstrain;
struct FnSetMoveTimer { int funcName = -1; } g_fnSetMoveTimer;

// ---- runtime state (single player / small fixed caches, zero heap allocations)
// M-01 / M-02
void* g_lockLastTarget = nullptr;
double g_lockYawRem = 0.0, g_breakYawRem = 0.0;

// M-03 / M-07 / PM2-05
void* g_constrainMove = nullptr;
float g_constrainMoveTime = -1.0f;
int g_constrainAxis = 0;
AxisCarry g_constrainState[2];
void* g_walkCamSelf = nullptr;
double g_walkCamHitTime = 0.0;

// M-09
struct FaceSlot { void* pawn = nullptr; int lastYaw = 0; float lastTimeLeft = 0.0f; double rem = 0.0; uint32_t stamp = 0; };
constexpr int kFaceSlots = 16;
FaceSlot g_faceSlots[kFaceSlots];
uint32_t g_faceStamp = 0;

FaceSlot& GetFaceSlot(void* pawn) {
    ++g_faceStamp;
    int freeIdx = -1, oldestIdx = 0;
    uint32_t oldestStamp = g_faceSlots[0].stamp;
    for (int i = 0; i < kFaceSlots; ++i) {
        if (g_faceSlots[i].pawn == pawn) { g_faceSlots[i].stamp = g_faceStamp; return g_faceSlots[i]; }
        if (!g_faceSlots[i].pawn && freeIdx < 0) freeIdx = i;
        if (g_faceSlots[i].stamp < oldestStamp) { oldestStamp = g_faceSlots[i].stamp; oldestIdx = i; }
    }
    int idx = freeIdx >= 0 ? freeIdx : oldestIdx;
    g_faceSlots[idx] = { pawn, 0, -1.0f, 0.0, g_faceStamp };
    return g_faceSlots[idx];
}

// M-10
void* g_climbMove = nullptr;
float g_climbMoveTime = -1.0f;
double g_climbPitchRem = 0.0;

// PM2-02
void* g_walkSelf = nullptr;
float g_walkMoveTime = -1.0f;
double g_walkIdleAccum = kIdleResetInterval;
bool g_inWalkUpdateView = false;
bool g_walkSkipIdleReset = false;
FName g_idleTimerName = { 0, 0 };
bool g_idleTimerNameSet = false;

// ---- shared helpers for script handlers
inline void AbortLookAtDirect(void* move) {
    SetBool(move, g_bMoveLookAtLoc, false);
    SetBool(move, g_bMoveLookAtAngle, false);
    ub::At<float>(move, g_offMoveLookAtDur) = -1.0f;
}

inline bool HasLookInput(void* move, float dt, bool checkYaw, bool checkPitch) {
    if (!g_clsTdPC || !(dt > 0.0f)) return false;
    void* pawn = ub::At<void*>(move, g_offMovePawnOwner);
    if (!pawn) return false;
    void* ctrl = ub::At<void*>(pawn, g_offPawnCtrl);
    if (!ctrl || !ub::IsA(ctrl, g_clsTdPC)) return false;
    if (!GetBool(ctrl, g_bPCRightStickDeadZone)) return false;
    void* pi = ub::At<void*>(ctrl, g_offPCInput);
    if (!pi) return false;
    if (checkYaw) {
        float mod = CalcRotSpeedMod(ub::At<Rot3>(ctrl, g_offActorRot).pitch, ub::At<Rot3>(pawn, g_offActorRot).pitch);
        if (HasRateLookInput(ub::At<float>(pi, g_offPIaTurn), mod, dt)) return true;
    }
    if (checkPitch) {
        if (HasRateLookInput(ub::At<float>(pi, g_offPIaLookUp), 1.0f, dt)) return true;
    }
    return false;
}

// ---- script hook handlers

// M-01, M-02, PM2-01: TdMove.UpdateMeleeAutoLockOn
void OnUpdateMeleeAutoLockOn(ub::ScriptCall& c) {
    void* tdpc = c.local<void*>(g_fnLockOn.tdPC);
    float dt = c.local<float>(g_fnLockOn.dt);
    Rot3 viewRot = c.local<Rot3>(g_fnLockOn.viewRot);
    Rot3* outDelta = OutParmPtr<Rot3>(c.f, g_fnLockOn.outDelta);
    if (!tdpc || !outDelta) { c.original(); return; }

    float prevInterp = ub::At<float>(tdpc, g_offPCTargetInterp);
    int origYaw = outDelta->yaw;
    // Force TargetingPawnInterp = 1.0 during original() so the lock-on branch skips truncating RLerp
    // and writes exact NormalizeRotAxis(FocusRotation.Yaw - ViewRotation.Yaw) (including Hips bone).
    ub::At<float>(tdpc, g_offPCTargetInterp) = 1.0f;
    c.original();

    void* tgt = ub::At<void*>(tdpc, g_offPCTargetPawn);
    if (!tgt) {
        if (ub::At<float>(tdpc, g_offPCTargetInterp) == 1.0f) ub::At<float>(tdpc, g_offPCTargetInterp) = prevInterp;
        g_lockLastTarget = nullptr; g_lockYawRem = 0.0; g_breakYawRem = 0.0;
        return;
    }

    void* pawn = ub::At<void*>(c.self, g_offMovePawnOwner);
    if (!pawn) return;

    float afterInterp = ub::At<float>(tdpc, g_offPCTargetInterp);
    if (afterInterp == 0.0f) {
        // Hard breakaway or soft-lock breakaway branch.
        g_lockYawRem = 0.0;
        bool disarm = ub::At<uint8_t>(pawn, g_offPawnMoveState) == 18;
        void* pi = ub::At<void*>(tdpc, g_offPCInput);
        bool hardBreak = false;
        if (!disarm && pi) {
            float rjr = ub::At<float>(pi, g_offPIRawJoyRight);
            float rjlr = ub::At<float>(pi, g_offPIRawJoyLookRight);
            hardBreak = (rjr > 0.7f && rjlr < -0.7f) || (rjr < -0.7f && rjlr > 0.7f);
        }
        if (hardBreak) {
            g_breakYawRem = 0.0;
            return;
        }
        if (tgt != g_lockLastTarget) { g_breakYawRem = 0.0; g_lockLastTarget = tgt; }
        Vec3 tgtLoc = ub::At<Vec3>(tgt, g_offActorLoc);
        Vec3 pawnLoc = ub::At<Vec3>(pawn, g_offActorLoc);
        int toTargetYaw = Wrap((int)std::lround(std::atan2((double)tgtLoc.y - pawnLoc.y, (double)tgtLoc.x - pawnLoc.x) * kRadToUU));
        int toTargetDelta = Wrap(toTargetYaw - Wrap(ub::At<Rot3>(tdpc, g_offActorRot).yaw));
        float cutoff = ub::At<float>(tdpc, g_offPCCutoffAngle);
        float strength = ub::At<float>(tgt, g_offPawnSoftLock);
        if (cutoff > 0.0f) {
            double scale = SoftLockBreakScale(std::fabs((double)toTargetDelta), cutoff, strength);
            outDelta->yaw = ScaleWithCarry(origYaw, scale, g_breakYawRem);
        }
        return;
    }

    // Lock-on branch (original wrote FocusRotation.Yaw - ViewRotation.Yaw into outDelta->yaw).
    g_breakYawRem = 0.0;
    if (prevInterp <= 0.0f || tgt != g_lockLastTarget) { g_lockYawRem = 0.0; g_lockLastTarget = tgt; }
    int focusYaw = Wrap(viewRot.yaw + outDelta->yaw);
    void* ctrl = ub::At<void*>(pawn, g_offPawnCtrl);
    int ctrlYaw = Wrap(ctrl ? ub::At<Rot3>(ctrl, g_offActorRot).yaw : viewRot.yaw);
    float newInterp = prevInterp;
    int stepI = StepAutoLockYaw(ctrlYaw, focusYaw, prevInterp, dt, newInterp, g_lockYawRem);
    ub::At<float>(tdpc, g_offPCTargetInterp) = newInterp;
    outDelta->yaw = Wrap((ctrlYaw + stepI) - viewRot.yaw);
}

// M-03, M-07, PM2-05: TdMove.ConstrainAxis (full replacement; writes out int DeltaAngle via OutParmRec)
void OnConstrainAxis(ub::ScriptCall& c) {
    int angle = c.local<int>(g_fnConstrain.angle);
    int minAngle = c.local<int>(g_fnConstrain.minA);
    int maxAngle = c.local<int>(g_fnConstrain.maxA);
    float speed = c.local<float>(g_fnConstrain.speed);
    int* deltaAngle = OutParmPtr<int>(c.f, g_fnConstrain.delta);
    if (!deltaAngle) return;

    if (c.self != g_constrainMove) {
        g_constrainMove = c.self;
        g_constrainMoveTime = ub::At<float>(c.self, g_offMoveActiveTime);
        g_constrainState[0] = {};
        g_constrainState[1] = {};
        g_constrainAxis = 0;
    }
    int axis = g_constrainAxis & 1;
    ++g_constrainAxis;

    bool walkCam = (axis == 1) && (c.self == g_walkCamSelf) && (angle < minAngle) && (angle < 0) &&
                   (minAngle <= 0) && (minAngle == ub::At<Rot3>(c.self, g_offMoveMinLook).pitch);
    ConstrainAxisStep(angle, minAngle, maxAngle, speed, *deltaAngle, g_constrainState[axis], walkCam, g_walkCamHitTime);
}

// M-06 / PM2-07 + ConstrainAxis axis-slot management: TdMove.UpdateViewRotation
void OnMoveUpdateView(ub::ScriptCall& c) {
    float dt = c.local<float>(g_fnMoveUV.dt);
    float activeTime = ub::At<float>(c.self, g_offMoveActiveTime);
    if (c.self != g_constrainMove || activeTime < g_constrainMoveTime) {
        g_constrainMove = c.self;
        g_constrainState[0] = {};
        g_constrainState[1] = {};
    }
    g_constrainMoveTime = activeTime;
    g_constrainAxis = 0;

    bool lookAt = GetBool(c.self, g_bMoveLookAtLoc) || GetBool(c.self, g_bMoveLookAtAngle);
    float origT = ub::At<float>(c.self, g_offMoveLookAtInterpTime);
    float effT = origT;
    bool swappedT = false;
    if (lookAt && origT > 0.0f && dt > 0.0f) {
        effT = EffectiveLookAtTime(origT, dt);
        ub::At<float>(c.self, g_offMoveLookAtInterpTime) = effT;
        swappedT = true;
    }

    c.original();

    if (swappedT && ub::At<float>(c.self, g_offMoveLookAtInterpTime) == effT) {
        ub::At<float>(c.self, g_offMoveLookAtInterpTime) = origT;
    }
    if (g_constrainAxis == 0) {
        g_constrainState[0] = {};
        g_constrainState[1] = {};
    }
}

// PM2-05: TdMove_Walking.CheckForCameraCollision
void OnWalkingCheckCamCollision(ub::ScriptCall& c) {
    c.original();
    void* pawn = ub::At<void*>(c.self, g_offMovePawnOwner);
    if (pawn && ub::At<uint8_t>(pawn, g_offPawnAgainstWall) == 0 && GetBool(c.self, g_bMoveConstrainLook)) {
        int camPitch = Wrap(c.local<Rot3>(g_fnWalkCam.camRot).pitch);
        int minPitch = ub::At<Rot3>(c.self, g_offMoveMinLook).pitch;
        if (camPitch < 0 && minPitch > camPitch && minPitch <= 0) {
            g_walkCamSelf = c.self;
            g_walkCamHitTime = (double)minPitch / (double)camPitch;
            return;
        }
    }
    if (g_walkCamSelf == c.self) g_walkCamSelf = nullptr;
}

// M-04: TdMove_GrabJump.UpdateViewRotation
void OnGrabJumpUpdateView(ub::ScriptCall& c) {
    float dt = c.local<float>(g_fnGrabJumpUV.dt);
    Rot3* deltaRot = OutParmPtr<Rot3>(c.f, g_fnGrabJumpUV.deltaRot);
    if (!deltaRot) { c.original(); return; }

    float activeTime = ub::At<float>(c.self, g_offMoveActiveTime);
    int deltaJumpYaw = ub::At<int>(c.self, g_offGrabJumpDeltaYaw);
    void* pawn = ub::At<void*>(c.self, g_offMovePawnOwner);
    void* ctrl = pawn ? ub::At<void*>(pawn, g_offPawnCtrl) : nullptr;
    bool isTdPC = ctrl && g_clsTdPC && ub::IsA(ctrl, g_clsTdPC);

    bool haveFloatYaw = false;
    double floatYaw = 0.0;
    if (isTdPC && GetBool(ctrl, g_bPCRightStickDeadZone)) {
        void* pi = ub::At<void*>(ctrl, g_offPCInput);
        if (pi) {
            float mod = CalcRotSpeedMod(ub::At<Rot3>(ctrl, g_offActorRot).pitch, ub::At<Rot3>(pawn, g_offActorRot).pitch);
            double candidate = (double)ub::At<float>(pi, g_offPIaTurn) * (double)mod;
            if ((int)candidate == deltaRot->yaw) { haveFloatYaw = true; floatYaw = candidate; }
        }
    }

    bool suppress = GrabJumpShouldSuppressYaw(activeTime, deltaJumpYaw, deltaRot->yaw, haveFloatYaw, floatYaw, dt);
    if (suppress) {
        if (isTdPC) SetBool(ctrl, g_bPCRightStickDeadZone, false);
        deltaRot->yaw = 0;
        c.original();
        return;
    }

    // Prevent false stock trigger at low frame rates (dt > 1/62 where |DeltaRot.Yaw| > 300 is still below threshold).
    ub::At<int>(c.self, g_offGrabJumpDeltaYaw) = 0;
    c.original();
    ub::At<int>(c.self, g_offGrabJumpDeltaYaw) = deltaJumpYaw;
}

// M-09: TdPawn.FaceRotation
void OnFaceRotation(ub::ScriptCall& c) {
    float timeLeft = ub::At<float>(c.self, g_offPawnFaceRotLeft);
    float dt = c.local<float>(g_fnFaceRot.dt);
    if (!(timeLeft > 0.0f) || !(dt > 0.0f)) {
        for (auto& s : g_faceSlots) if (s.pawn == c.self) { s.rem = 0.0; s.lastTimeLeft = timeLeft; break; }
        c.original();
        return;
    }

    Rot3& newRotRef = c.local<Rot3>(g_fnFaceRot.newRot);
    Rot3 origNewRot = newRotRef;
    int curYaw = Wrap(ub::At<Rot3>(c.self, g_offActorRot).yaw);

    FaceSlot& slot = GetFaceSlot(c.self);
    if (curYaw != slot.lastYaw || timeLeft > slot.lastTimeLeft + 1e-4f) slot.rem = 0.0;
    double nextRem = slot.rem;
    int stepI = StepFaceRotationYaw(curYaw, origNewRot.yaw, timeLeft, dt, nextRem);

    // Feed our exact stepI with FaceRotationTimeLeft = dt so original() checks bIsUsingRootRotation,
    // InFreeCam(), and bDisableFaceRotation, and invokes SetRotation() natively with stepI.
    newRotRef.yaw = Wrap(curYaw + stepI);
    ub::At<float>(c.self, g_offPawnFaceRotLeft) = dt;
    c.original();
    newRotRef = origNewRot;

    if (ub::At<float>(c.self, g_offPawnFaceRotLeft) == dt) {
        // Early return in original() (root rotation / FreeCam / disabled): restore untouched.
        ub::At<float>(c.self, g_offPawnFaceRotLeft) = timeLeft;
    } else {
        float newLeft = timeLeft - dt;
        ub::At<float>(c.self, g_offPawnFaceRotLeft) = newLeft;
        slot.rem = (newLeft > 0.0f) ? nextRem : 0.0;
        slot.lastYaw = Wrap(ub::At<Rot3>(c.self, g_offActorRot).yaw);
        slot.lastTimeLeft = newLeft;
    }
}

// M-10: TdMove_Climb.PostConstrainCamera (full replacement; writes out Rotator DeltaRot via OutParmRec)
void OnClimbPostConstrain(ub::ScriptCall& c) {
    Rot3 amount = c.local<Rot3>(g_fnPostConstrain.amount);
    Rot3* deltaRot = OutParmPtr<Rot3>(c.f, g_fnPostConstrain.deltaRot);
    if (!deltaRot) return;

    float activeTime = ub::At<float>(c.self, g_offMoveActiveTime);
    if (c.self != g_climbMove || activeTime < g_climbMoveTime) { g_climbMove = c.self; g_climbPitchRem = 0.0; }
    g_climbMoveTime = activeTime;

    void* pawn = ub::At<void*>(c.self, g_offMovePawnOwner);
    void* ctrl = pawn ? ub::At<void*>(pawn, g_offPawnCtrl) : nullptr;
    if (!pawn || !ctrl) { g_climbPitchRem = 0.0; return; }

    Rot3 ctrlRot = ub::At<Rot3>(ctrl, g_offActorRot);
    Rot3 pawnRot = ub::At<Rot3>(pawn, g_offActorRot);
    if (std::abs(Wrap(ctrlRot.yaw - pawnRot.yaw)) > 12000) { g_climbPitchRem = 0.0; return; }

    if (amount.pitch < 0) {
        bool rightSide = (ctrlRot.yaw - pawnRot.yaw) > 0;
        bool active = rightSide ? (deltaRot->yaw >= 0) : (deltaRot->yaw <= 0);
        if (active) {
            int halfI = CarryHalfPitch(amount.pitch, g_climbPitchRem);
            if (rightSide) deltaRot->yaw -= halfI;
            else           deltaRot->yaw += halfI;
        } else {
            g_climbPitchRem = 0.0;
        }
    } else {
        g_climbPitchRem = 0.0;
    }
}

// PM2-03: "DeltaRot.Yaw/Pitch != 0" gates
void OnLedgeWalkUpdateView(ub::ScriptCall& c) {
    float dt = c.local<float>(g_fnLedgeUV.dt);
    Rot3* dr = OutParmPtr<Rot3>(c.f, g_fnLedgeUV.deltaRot);
    if (dr && dr->yaw == 0 && dr->pitch == 0 && HasLookInput(c.self, dt, true, true)) AbortLookAtDirect(c.self);
    c.original();
}

void OnSoftLandingUpdateView(ub::ScriptCall& c) {
    float dt = c.local<float>(g_fnSoftLandUV.dt);
    c.original();
    if (HasLookInput(c.self, dt, true, false)) AbortLookAtDirect(c.self);
}

void On180TurnInAirUpdateView(ub::ScriptCall& c) {
    float dt = c.local<float>(g_fn180AirUV.dt);
    c.original();
    if (HasLookInput(c.self, dt, true, false)) AbortLookAtDirect(c.self);
}

void OnZipLineUpdateView(ub::ScriptCall& c) {
    float dt = c.local<float>(g_fnZipUV.dt);
    c.original();
    if (HasLookInput(c.self, dt, true, false)) {
        AbortLookAtDirect(c.self);
        SetBool(c.self, g_bZipLookAssist, false);
    }
}

void OnGrabUpdateView(ub::ScriptCall& c) {
    float dt = c.local<float>(g_fnGrabUV.dt);
    Rot3* dr = OutParmPtr<Rot3>(c.f, g_fnGrabUV.deltaRot);
    if (dr && dr->yaw == 0 && dr->pitch == 0 &&
        !GetBool(c.self, g_bGrabVertigo) && ub::At<uint8_t>(c.self, g_offGrabFoldedType) == 0 &&
        HasLookInput(c.self, dt, true, true)) {
        AbortLookAtDirect(c.self);
    }
    c.original();
}

// PM2-02 + PM2-03: TdMove_Walking.UpdateViewRotation, GetNewIdleTriggerTime, TdMove.SetMoveTimer
struct WalkGuard {
    bool prevIn, prevSkip;
    WalkGuard(bool skip) : prevIn(g_inWalkUpdateView), prevSkip(g_walkSkipIdleReset) {
        g_inWalkUpdateView = true;
        g_walkSkipIdleReset = skip;
    }
    ~WalkGuard() { g_inWalkUpdateView = prevIn; g_walkSkipIdleReset = prevSkip; }
};

void OnWalkingUpdateView(ub::ScriptCall& c) {
    float dt = c.local<float>(g_fnWalkUV.dt);
    Rot3* dr = OutParmPtr<Rot3>(c.f, g_fnWalkUV.deltaRot);
    void* pawn = ub::At<void*>(c.self, g_offMovePawnOwner);
    uint8_t walkState = pawn ? ub::At<uint8_t>(pawn, g_offPawnWalkState) : 0;
    bool playingIdle = GetBool(c.self, g_bWalkPlayingIdle);
    float activeTime = ub::At<float>(c.self, g_offMoveActiveTime);

    if (c.self != g_walkSelf || activeTime < g_walkMoveTime) {
        g_walkSelf = c.self;
        g_walkIdleAccum = kIdleResetInterval;
    }
    g_walkMoveTime = activeTime;

    bool rawMoving = dr && (dr->yaw != 0 || dr->pitch != 0);
    bool subUnitLook = !rawMoving && HasLookInput(c.self, dt, true, true);
    bool active = (walkState > 0) || rawMoving || subUnitLook;
    bool shouldRun = ShouldRunWalkingIdleReset(active, playingIdle, dt, g_walkIdleAccum);
    bool skipReset = active && !shouldRun;

    bool spoofWalk = (pawn != nullptr) && (walkState == 0) && subUnitLook && (playingIdle || shouldRun);
    if (spoofWalk) ub::At<uint8_t>(pawn, g_offPawnWalkState) = 1;
    {
        WalkGuard guard(skipReset);
        c.original();
    }
    if (spoofWalk) ub::At<uint8_t>(pawn, g_offPawnWalkState) = 0;
}

void OnWalkingGetNewIdleTime(ub::ScriptCall& c) {
    if (g_inWalkUpdateView && g_walkSkipIdleReset && g_idleTimerNameSet) {
        if (c.result) *(float*)c.result = 30.0f;
        return;
    }
    c.original();
}

void OnSetMoveTimer(ub::ScriptCall& c) {
    FName funcName = c.local<FName>(g_fnSetMoveTimer.funcName);
    if (g_inWalkUpdateView) {
        if (g_walkSkipIdleReset && g_idleTimerNameSet && funcName == g_idleTimerName) return;
        if (!g_idleTimerNameSet) { g_idleTimerName = funcName; g_idleTimerNameSet = true; }
    }
    auto& arr = ub::At<TArrayName>(c.self, g_offMoveTimerFunctions);
    bool exists = false;
    int32_t prevNum = arr.num;
    if (arr.data && prevNum > 0) {
        for (int32_t i = 0; i < prevNum; ++i)
            if (arr.data[i] == funcName) { exists = true; break; }
    }
    c.original();
    if (exists && arr.num == prevNum + 1 && arr.data && arr.data[prevNum] == funcName)
        arr.num = prevNum;
}

// PM2-04: TdMove_WallRun.CanDoMove
void OnWallRunCanDoMove(ub::ScriptCall& c) {
    void* pawn = ub::At<void*>(c.self, g_offMovePawnOwner);
    void* wi = pawn ? ub::At<void*>(pawn, g_offActorWorldInfo) : nullptr;
    if (!pawn || !wi) { c.original(); return; }

    float dt = ub::At<float>(wi, g_offWIDeltaSec);
    Vec3 loc = ub::At<Vec3>(pawn, g_offActorLoc);
    Vec3 vel = ub::At<Vec3>(pawn, g_offActorVel);
    Vec3& lastJump = ub::At<Vec3>(pawn, g_offPawnLastJumpLoc);

    if (WallRunTunneledPastJumpSphere(loc, vel, lastJump, dt)) {
        Vec3 saved = lastJump;
        lastJump = loc;
        c.original();
        lastJump = saved;
        return;
    }
    c.original();
}

// ---- engineReady registration
bool ResolveUV(const char* path, FnUpdateView& out) {
    void* fn = ub::FindObject("Function", path);
    if (!fn) return false;
    out.dt = ub::FieldOffset(fn, "DeltaTime");
    out.outRot = FindOutParm(fn, "out_Rotation");
    out.deltaRot = FindOutParm(fn, "DeltaRot");
    return out.dt >= 0 && ValidOut(out.outRot) && ValidOut(out.deltaRot);
}

void Ready() {
    void* clsActor   = ub::FindObject("Class", "Engine.Actor");
    void* clsPawn    = ub::FindObject("Class", "Engine.Pawn");
    void* clsPC      = ub::FindObject("Class", "Engine.PlayerController");
    void* clsPI      = ub::FindObject("Class", "Engine.PlayerInput");
    void* clsWI      = ub::FindObject("Class", "Engine.WorldInfo");
    g_clsTdPC        = ub::FindObject("Class", "TdGame.TdPlayerController");
    void* clsTdPawn  = ub::FindObject("Class", "TdGame.TdPawn");
    void* clsTdMove  = ub::FindObject("Class", "TdGame.TdMove");
    void* clsGrabJmp = ub::FindObject("Class", "TdGame.TdMove_GrabJump");
    void* clsGrab    = ub::FindObject("Class", "TdGame.TdMove_Grab");

    if (clsActor) {
        g_offActorLoc       = ub::FieldOffset(clsActor, "Location");
        g_offActorRot       = ub::FieldOffset(clsActor, "Rotation");
        g_offActorVel       = ub::FieldOffset(clsActor, "Velocity");
        g_offActorWorldInfo = ub::FieldOffset(clsActor, "WorldInfo");
    }
    if (clsPawn)  g_offPawnCtrl = ub::FieldOffset(clsPawn, "Controller");
    if (clsPC)    g_offPCInput  = ub::FieldOffset(clsPC, "PlayerInput");
    if (clsPI) {
        g_offPIRawJoyRight     = ub::FieldOffset(clsPI, "RawJoyRight");
        g_offPIRawJoyLookRight = ub::FieldOffset(clsPI, "RawJoyLookRight");
        g_offPIaTurn           = ub::FieldOffset(clsPI, "aTurn");
        g_offPIaLookUp         = ub::FieldOffset(clsPI, "aLookUp");
    }
    if (clsWI) g_offWIDeltaSec = ub::FieldOffset(clsWI, "DeltaSeconds");
    if (g_clsTdPC) {
        g_offPCTargetPawn   = ub::FieldOffset(g_clsTdPC, "TargetingPawn");
        g_offPCTargetInterp = ub::FieldOffset(g_clsTdPC, "TargetingPawnInterp");
        g_offPCCutoffAngle  = ub::FieldOffset(g_clsTdPC, "TargetingCutoffAngle");
    }
    g_bPCRightStickDeadZone = FindBool("TdGame.TdPlayerController.bRightThumbStickPassedDeadZone");

    if (clsTdPawn) {
        g_offPawnMoveState   = ub::FieldOffset(clsTdPawn, "MovementState");
        g_offPawnSoftLock    = ub::FieldOffset(clsTdPawn, "SoftLockStrength");
        g_offPawnFaceRotLeft = ub::FieldOffset(clsTdPawn, "FaceRotationTimeLeft");
        g_offPawnWalkState   = ub::FieldOffset(clsTdPawn, "CurrentWalkingState");
        g_offPawnAgainstWall = ub::FieldOffset(clsTdPawn, "AgainstWallState");
        g_offPawnLastJumpLoc = ub::FieldOffset(clsTdPawn, "LastJumpLocation");
    }
    if (clsTdMove) {
        g_offMovePawnOwner        = ub::FieldOffset(clsTdMove, "PawnOwner");
        g_offMoveActiveTime       = ub::FieldOffset(clsTdMove, "MoveActiveTime");
        g_offMoveLookAtInterpTime = ub::FieldOffset(clsTdMove, "LookAtTargetInterpolationTime");
        g_offMoveLookAtDur        = ub::FieldOffset(clsTdMove, "LookAtTargetDuration");
        g_offMoveMinLook          = ub::FieldOffset(clsTdMove, "MinLookConstraint");
        g_offMoveTimerFunctions   = ub::FieldOffset(clsTdMove, "TimerFunctions");
    }
    g_bMoveConstrainLook = FindBool("TdGame.TdMove.bConstrainLook");
    g_bMoveLookAtLoc     = FindBool("TdGame.TdMove.bLookAtTargetLocation");
    g_bMoveLookAtAngle   = FindBool("TdGame.TdMove.bLookAtTargetAngle");

    if (clsGrabJmp) g_offGrabJumpDeltaYaw = ub::FieldOffset(clsGrabJmp, "DeltaJumpYaw");
    if (clsGrab)    g_offGrabFoldedType   = ub::FieldOffset(clsGrab, "CurrentFoldedType");
    g_bGrabVertigo     = FindBool("TdGame.TdMove_Grab.bHangFreeVertigoEffect");
    g_bZipLookAssist   = FindBool("TdGame.TdMove_ZipLine.bZipLineLookAssist");
    g_bWalkPlayingIdle = FindBool("TdGame.TdMove_Walking.bIsPlayingIdleAnim");

    int installed = 0;

    // M-01, M-02, PM2-01
    if (void* fn = ub::FindObject("Function", "TdGame.TdMove.UpdateMeleeAutoLockOn")) {
        g_fnLockOn.tdPC     = ub::FieldOffset(fn, "TdPC");
        g_fnLockOn.dt       = ub::FieldOffset(fn, "DeltaTime");
        g_fnLockOn.viewRot  = ub::FieldOffset(fn, "ViewRotation");
        g_fnLockOn.outDelta = FindOutParm(fn, "out_DeltaRotation");
        if (g_fnLockOn.tdPC >= 0 && g_fnLockOn.dt >= 0 && g_fnLockOn.viewRot >= 0 && ValidOut(g_fnLockOn.outDelta) &&
            g_offMovePawnOwner >= 0 && g_offPawnCtrl >= 0 && g_offPawnMoveState >= 0 && g_offPawnSoftLock >= 0 &&
            g_offActorLoc >= 0 && g_offActorRot >= 0 && g_offPCInput >= 0 &&
            g_offPIRawJoyRight >= 0 && g_offPIRawJoyLookRight >= 0 &&
            g_offPCTargetPawn >= 0 && g_offPCTargetInterp >= 0 && g_offPCCutoffAngle >= 0) {
            if (ub::HookScript("TdGame.TdMove.UpdateMeleeAutoLockOn", OnUpdateMeleeAutoLockOn)) ++installed;
        } else ub::Log("SKIP look/UpdateMeleeAutoLockOn: missing fields");
    }

    // M-03, M-07, PM2-05
    if (void* fn = ub::FindObject("Function", "TdGame.TdMove.ConstrainAxis")) {
        g_fnConstrain.angle = ub::FieldOffset(fn, "Angle");
        g_fnConstrain.minA  = ub::FieldOffset(fn, "MinAngle");
        g_fnConstrain.maxA  = ub::FieldOffset(fn, "MaxAngle");
        g_fnConstrain.speed = ub::FieldOffset(fn, "InterpolateSpeed");
        g_fnConstrain.delta = FindOutParm(fn, "DeltaAngle");
        if (g_fnConstrain.angle >= 0 && g_fnConstrain.minA >= 0 && g_fnConstrain.maxA >= 0 &&
            g_fnConstrain.speed >= 0 && ValidOut(g_fnConstrain.delta) &&
            g_offMoveActiveTime >= 0 && g_offMoveMinLook >= 0) {
            if (ub::HookScript("TdGame.TdMove.ConstrainAxis", OnConstrainAxis)) ++installed;
        } else ub::Log("SKIP look/ConstrainAxis: missing fields");
    }
    if (void* fn = ub::FindObject("Function", "TdGame.TdMove_Walking.CheckForCameraCollision")) {
        g_fnWalkCam.camRot = ub::FieldOffset(fn, "CameraRotation");
        if (g_fnWalkCam.camRot >= 0 && g_offMovePawnOwner >= 0 && g_offPawnAgainstWall >= 0 &&
            g_offMoveMinLook >= 0 && ValidBool(g_bMoveConstrainLook)) {
            if (ub::HookScript("TdGame.TdMove_Walking.CheckForCameraCollision", OnWalkingCheckCamCollision)) ++installed;
        } else ub::Log("SKIP look/Walking.CheckForCameraCollision: missing fields");
    }

    // M-06 / PM2-07 + ConstrainAxis slot reset
    if (ResolveUV("TdGame.TdMove.UpdateViewRotation", g_fnMoveUV) &&
        g_offMoveActiveTime >= 0 && g_offMoveLookAtInterpTime >= 0 &&
        ValidBool(g_bMoveLookAtLoc) && ValidBool(g_bMoveLookAtAngle)) {
        if (ub::HookScript("TdGame.TdMove.UpdateViewRotation", OnMoveUpdateView)) ++installed;
    } else ub::Log("SKIP look/TdMove.UpdateViewRotation: missing fields");

    // M-04
    if (ResolveUV("TdGame.TdMove_GrabJump.UpdateViewRotation", g_fnGrabJumpUV) &&
        g_offMoveActiveTime >= 0 && g_offGrabJumpDeltaYaw >= 0 && g_offMovePawnOwner >= 0 &&
        g_offPawnCtrl >= 0 && g_offActorRot >= 0 && g_offPCInput >= 0 && g_offPIaTurn >= 0 &&
        ValidBool(g_bPCRightStickDeadZone)) {
        if (ub::HookScript("TdGame.TdMove_GrabJump.UpdateViewRotation", OnGrabJumpUpdateView)) ++installed;
    } else ub::Log("SKIP look/GrabJump.UpdateViewRotation: missing fields");

    // M-09
    if (void* fn = ub::FindObject("Function", "TdGame.TdPawn.FaceRotation")) {
        g_fnFaceRot.newRot = ub::FieldOffset(fn, "NewRotation");
        g_fnFaceRot.dt     = ub::FieldOffset(fn, "DeltaTime");
        if (g_fnFaceRot.newRot >= 0 && g_fnFaceRot.dt >= 0 && g_offActorRot >= 0 && g_offPawnFaceRotLeft >= 0) {
            if (ub::HookScript("TdGame.TdPawn.FaceRotation", OnFaceRotation)) ++installed;
        } else ub::Log("SKIP look/TdPawn.FaceRotation: missing fields");
    }

    // M-10
    if (void* fn = ub::FindObject("Function", "TdGame.TdMove_Climb.PostConstrainCamera")) {
        g_fnPostConstrain.amount   = ub::FieldOffset(fn, "ConstrainAmount");
        g_fnPostConstrain.deltaRot = FindOutParm(fn, "DeltaRot");
        if (g_fnPostConstrain.amount >= 0 && ValidOut(g_fnPostConstrain.deltaRot) &&
            g_offMoveActiveTime >= 0 && g_offMovePawnOwner >= 0 && g_offPawnCtrl >= 0 && g_offActorRot >= 0) {
            if (ub::HookScript("TdGame.TdMove_Climb.PostConstrainCamera", OnClimbPostConstrain)) ++installed;
        } else ub::Log("SKIP look/Climb.PostConstrainCamera: missing fields");
    }

    // PM2-03 look-input helpers ready?
    bool lookGateReady = g_clsTdPC && g_offMovePawnOwner >= 0 && g_offPawnCtrl >= 0 &&
        g_offActorRot >= 0 && g_offPCInput >= 0 && g_offPIaTurn >= 0 && g_offPIaLookUp >= 0 &&
        g_offMoveLookAtDur >= 0 && ValidBool(g_bPCRightStickDeadZone) &&
        ValidBool(g_bMoveLookAtLoc) && ValidBool(g_bMoveLookAtAngle);
    if (lookGateReady) {
        if (ResolveUV("TdGame.TdMove_LedgeWalk.UpdateViewRotation", g_fnLedgeUV))
            if (ub::HookScript("TdGame.TdMove_LedgeWalk.UpdateViewRotation", OnLedgeWalkUpdateView)) ++installed;
        if (ResolveUV("TdGame.TdMove_SoftLanding.UpdateViewRotation", g_fnSoftLandUV))
            if (ub::HookScript("TdGame.TdMove_SoftLanding.UpdateViewRotation", OnSoftLandingUpdateView)) ++installed;
        if (ResolveUV("TdGame.TdMove_180TurnInAir.UpdateViewRotation", g_fn180AirUV))
            if (ub::HookScript("TdGame.TdMove_180TurnInAir.UpdateViewRotation", On180TurnInAirUpdateView)) ++installed;
        if (ResolveUV("TdGame.TdMove_ZipLine.UpdateViewRotation", g_fnZipUV) && ValidBool(g_bZipLookAssist))
            if (ub::HookScript("TdGame.TdMove_ZipLine.UpdateViewRotation", OnZipLineUpdateView)) ++installed;
        if (ResolveUV("TdGame.TdMove_Grab.UpdateViewRotation", g_fnGrabUV) &&
            ValidBool(g_bGrabVertigo) && g_offGrabFoldedType >= 0)
            if (ub::HookScript("TdGame.TdMove_Grab.UpdateViewRotation", OnGrabUpdateView)) ++installed;
    } else ub::Log("SKIP look/PM2-03 gates: missing fields");

    // PM2-02 + PM2-03 Walking
    if (void* fn = ub::FindObject("Function", "TdGame.TdMove.SetMoveTimer")) {
        g_fnSetMoveTimer.funcName = ub::FieldOffset(fn, "FuncName");
        if (g_fnSetMoveTimer.funcName >= 0 && g_offMoveTimerFunctions >= 0) {
            if (ub::HookScript("TdGame.TdMove.SetMoveTimer", OnSetMoveTimer)) ++installed;
        } else ub::Log("SKIP look/SetMoveTimer: missing fields");
    }
    if (lookGateReady && ResolveUV("TdGame.TdMove_Walking.UpdateViewRotation", g_fnWalkUV) &&
        g_offPawnWalkState >= 0 && g_offMoveActiveTime >= 0 && ValidBool(g_bWalkPlayingIdle)) {
        if (ub::HookScript("TdGame.TdMove_Walking.UpdateViewRotation", OnWalkingUpdateView)) ++installed;
        if (ub::HookScript("TdGame.TdMove_Walking.GetNewIdleTriggerTime", OnWalkingGetNewIdleTime)) ++installed;
    } else ub::Log("SKIP look/Walking idle: missing fields");

    // PM2-04
    if (g_offMovePawnOwner >= 0 && g_offActorWorldInfo >= 0 && g_offWIDeltaSec >= 0 &&
        g_offActorLoc >= 0 && g_offActorVel >= 0 && g_offPawnLastJumpLoc >= 0) {
        if (ub::HookScript("TdGame.TdMove_WallRun.CanDoMove", OnWallRunCanDoMove)) ++installed;
    } else ub::Log("SKIP look/WallRun.CanDoMove: missing fields");

    ub::Log("look: %d script hooks installed", installed);
}

} // namespace
UB_MODULE(look, "Look", nullptr, Ready, nullptr, nullptr);
