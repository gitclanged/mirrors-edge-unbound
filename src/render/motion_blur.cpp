// Frame-rate-independent smoothing in the render and HUD post-process path (62 Hz reference).
//
// 1. TdMotionBlur (FTdMotionBlurSceneProxy::Render, 0x12D42A0):
//    - Direction smoothing (0x12D4660): stock adds target * 0.1 per frame and renormalizes.
//      Here w = expm1(log1p(0.1 * dot(u, v)) * dt / kStockDt) / dot(u, v), which is bit-exact
//      at 62 Hz and matches the 62 Hz curve to < 0.05 deg from 31 Hz to 3968 Hz.
//    - Blur strength smoothing (0x12D4731): stock does target * 0.2 + prev * 0.8 per frame.
//      Here k = 0.8^(dt / kStockDt), exact closed form at any frame rate.
// 2. Reaction Time aiming-distance filter (UTdHudEffect_ReactionTime, 0x1262CA0):
//    - Stock does Used += (Norm - Used) * TargetingDistanceFilter (0.1) per frame with no dt.
//      Here alpha = 1 - (1 - filter)^(dt / kStockDt).
// 3. Saturation HUD effect fade-out (UTdHudEffect_Saturation, 0x1263760):
//    - Stock passes CurrentStrength back into FCubicInterp(Target, 0, Current, 0, rem / dur)
//      every frame, collapsing fade-out ~10x faster at 650 FPS than at 62 FPS.
//      Here each step raises smoothstep(t_eval) to dt / kStockDt (Riemann-aligned to 62 Hz).
// 4. Autofocus DOF smoothing (TdGame.TdHudEffectManager.UpdateDOF):
//    - Stock uses Euler AverageFocusDistance += (Hit - Avg) * Speed * dt; replaced with the
//      exact 62 Hz-equivalent exponential step.
#include "../core/script.h"
#include "../rate/engine62.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr uintptr_t kBlurDir    = 0x02057384; // static FVector SmoothedDir (x, y, z)
constexpr uintptr_t kBlurAmount = 0x02057380; // static float SmoothedAmount

// Switches (read at startup from [Graphics] in unbound.ini; restart required).
bool g_motionBlurRateFix = true;
bool g_hudSmoothingFix   = true;

// Real frame time (seconds) captured on the game thread each tick (aligned 32-bit float read on render thread).
volatile float g_frameDt = (float)ub::kStockDt;

// ---- Pure formulas (tested offline in tests/motion_blur_test.cpp)

double MotionBlurDirWeight(double dotUV, double dt) {
    if (!(dt > 0.0)) return 0.0;
    double r = dt / ub::kStockDt;
    if (std::fabs(dotUV) > 1e-5) {
        double arg = std::log1p(0.1 * dotUV) * r;
        if (arg > 12.0) arg = 12.0;
        else if (arg < -12.0) arg = -12.0;
        return std::expm1(arg) / dotUV;
    }
    return 0.1 * r;
}

void MotionBlurDirStep(const float cur[3], const float target[3], double dt, float out[3]) {
    double dot = (double)cur[0] * target[0] + (double)cur[1] * target[1] + (double)cur[2] * target[2];
    double w = MotionBlurDirWeight(dot, dt);
    out[0] = (float)((double)cur[0] + (double)target[0] * w);
    out[1] = (float)((double)cur[1] + (double)target[1] * w);
    out[2] = (float)((double)cur[2] + (double)target[2] * w);
}

float MotionBlurAmountStep(float cur, float target, double dt) {
    if (!(dt > 0.0)) return cur;
    double k = ub::DecayPerStockTick(0.8, dt);
    return (float)((double)target * (1.0 - k) + (double)cur * k);
}

float ReactionTimeFilterAlpha(float stockFilter, double dt) {
    if (!(dt > 0.0) || !(stockFilter > 0.0f)) return 0.0f;
    if (stockFilter >= 1.0f) return 1.0f;
    return (float)(-std::expm1(std::log1p(-(double)stockFilter) * (dt / ub::kStockDt)));
}

float SaturationFadeOutStep(float cur, float target, float remBefore, float dur, double dt) {
    if (!(dt > 0.0) || !(dur > 0.0f)) return cur;
    double remAfter = std::max(0.0, (double)remBefore - dt);
    double t = std::clamp((remAfter + 0.5 * (dt - ub::kStockDt)) / (double)dur, 0.0, 1.0);
    double s = t * t * (3.0 - 2.0 * t);
    if (s <= 0.0) return target;
    double k = std::pow(s, dt / ub::kStockDt);
    return (float)((double)target + ((double)cur - (double)target) * k);
}

float DofFocusStep(float cur, float hitDist, float speed, double dt) {
    if (!(dt > 0.0) || !(speed > 0.0f)) return cur;
    double a = (double)speed * ub::kStockDt;
    double frac = a >= 1.0 ? 1.0 : -std::expm1(std::log1p(-a) * (dt / ub::kStockDt));
    return (float)((double)cur + ((double)hitDist - (double)cur) * frac);
}

double SafeRenderDt() {
    float dt = g_frameDt;
    if (!(dt > 0.0f)) return 0.0;
    return dt > 0.25f ? 0.25 : (double)dt;
}

// ---- TdMotionBlur (0x12D42A0) mid-function thunks

void __cdecl SmoothDirHelper(float vx, float vy, float vz, float* out) {
    const float* cur = (const float*)kBlurDir;
    const float target[3] = { vx, vy, vz };
    if (!g_motionBlurRateFix) {
        out[0] = cur[0] + vx * 0.1f;
        out[1] = cur[1] + vy * 0.1f;
        out[2] = cur[2] + vz * 0.1f;
        return;
    }
    MotionBlurDirStep(cur, target, SafeRenderDt(), out);
}

void __cdecl SmoothAmtHelper(float target, float* out) {
    float cur = ub::Global<float>(kBlurAmount);
    if (!g_motionBlurRateFix) {
        *out = target * 0.2f + cur * 0.8f;
        return;
    }
    *out = MotionBlurAmountStep(cur, target, SafeRenderDt());
}

// Replaces 44 bytes at 0x12D4660..0x12D468C.
// In:  xmm0 = target.x, xmm1 = target.y, xmm2 = target.z; x87 st(0) holds 1e-8 (pushed at 0x12D462E).
// Out: xmm0 = new.x, xmm1 = new.y, xmm2 = new.z; st(0) restored; all GPRs and xmm3..7 preserved.
__declspec(naked) void DirSmoothSite() {
    __asm {
        pushad
        sub esp, 96                         // [0..79]=xmm3..7, [80]=saved st(0), [84..95]=out[3]
        fstp dword ptr [esp + 80]
        movups [esp +  0], xmm3
        movups [esp + 16], xmm4
        movups [esp + 32], xmm5
        movups [esp + 48], xmm6
        movups [esp + 64], xmm7
        lea eax, [esp + 84]
        push eax
        sub esp, 12
        movss [esp + 8], xmm2
        movss [esp + 4], xmm1
        movss [esp + 0], xmm0
        call SmoothDirHelper
        add esp, 16
        movss xmm0, [esp + 84]
        movss xmm1, [esp + 88]
        movss xmm2, [esp + 92]
        movups xmm3, [esp +  0]
        movups xmm4, [esp + 16]
        movups xmm5, [esp + 32]
        movups xmm6, [esp + 48]
        movups xmm7, [esp + 64]
        fld dword ptr [esp + 80]
        add esp, 96
        popad
        ret
    }
}

// Replaces 28 bytes at 0x12D4731..0x12D474D.
// In:  xmm0 = targetAmt; x87 stack empty.
// Out: xmm0 = new SmoothedAmount (next instruction stores xmm0 -> 0x2057380); GPRs & xmm1..7 preserved.
__declspec(naked) void AmtSmoothSite() {
    __asm {
        pushad
        sub esp, 116                        // [0..111]=xmm1..7, [112]=out
        movups [esp +  0], xmm1
        movups [esp + 16], xmm2
        movups [esp + 32], xmm3
        movups [esp + 48], xmm4
        movups [esp + 64], xmm5
        movups [esp + 80], xmm6
        movups [esp + 96], xmm7
        lea eax, [esp + 112]
        push eax
        sub esp, 4
        movss [esp], xmm0
        call SmoothAmtHelper
        add esp, 8
        movss xmm0, [esp + 112]
        movups xmm1, [esp +  0]
        movups xmm2, [esp + 16]
        movups xmm3, [esp + 32]
        movups xmm4, [esp + 48]
        movups xmm5, [esp + 64]
        movups xmm6, [esp + 80]
        movups xmm7, [esp + 96]
        add esp, 116
        popad
        ret
    }
}

// ---- UTdHudEffect_ReactionTime aiming distance filter (0x1262CA0, __thiscall, ret 4)
using FloatThis_t = void(__fastcall*)(void*, void*, float);
FloatThis_t oReactionTimeFilter;
void __fastcall HookReactionTimeFilter(void* self, void* edx, float timeDilation) {
    if (ub::Shared().inStep) return oReactionTimeFilter(self, edx, timeDilation);
    float& filter = ub::At<float>(self, 0xA0);
    float saved = filter;
    double dt = SafeRenderDt();
    if (g_hudSmoothingFix && dt > 0.0 && dt != ub::kStockDt)
        filter = ReactionTimeFilterAlpha(saved, dt);
    oReactionTimeFilter(self, edx, timeDilation);
    filter = saved;
}

// ---- UTdHudEffect_Saturation::Update (0x1263760, __thiscall, ret 4)
FloatThis_t oSaturationUpdate;
void __fastcall HookSaturationUpdate(void* self, void* edx, float dt) {
    if (!g_hudSmoothingFix || !(dt > 0.0f) || dt == (float)ub::kStockDt) {
        oSaturationUpdate(self, edx, dt);
        return;
    }
    float fadeInTimer  = ub::At<float>(self, 0x78);
    float fadeInDur    = ub::At<float>(self, 0x58);
    float fadeOutTimer = ub::At<float>(self, 0x84);
    float fadeOutDur   = ub::At<float>(self, 0x60);
    // Only the fade-out branch feeds CurrentStrength back into FCubicInterp.
    if ((fadeInTimer <= 0.0f || fadeInDur <= 0.0f) && fadeOutTimer > 0.0f && fadeOutDur > 0.0f) {
        float cur    = ub::At<float>(self, 0x8C);
        float target = ub::At<float>(self, 0x88);
        float next   = SaturationFadeOutStep(cur, target, fadeOutTimer, fadeOutDur, dt);
        float newRem = std::max(0.0f, fadeOutTimer - dt);
        ub::At<float>(self, 0x84) = newRem;
        ub::At<float>(self, 0x8C) = next;
        // Let original push CurrentStrength to MaterialInstance and toggle bShowInGame (passing dt=0 with FadeOutTimer=0 skips the CubicInterp overwrite).
        ub::At<float>(self, 0x84) = 0.0f;
        oSaturationUpdate(self, edx, 0.0f);
        ub::At<float>(self, 0x84) = newRem;
        return;
    }
    oSaturationUpdate(self, edx, dt);
}

// ---- UTdHudEffectManager::UpdateDOF script hook (AverageFocusDistance exponential step)
int g_dofDt = -1, g_dofAvg = -1, g_dofPP = -1, g_dofOuter = -1;
int g_ppAutoUp = -1, g_ppAutoDown = -1, g_ppAutoMax = -1, g_ppFocusDist = -1;
int g_hudHitDist = -1;

void HookUpdateDOF(ub::ScriptCall& c) {
    if (!g_hudSmoothingFix) { c.original(); return; }
    float dt = c.local<float>(g_dofDt);
    void* pp = c.field<void*>(g_dofPP);
    void* outer = ub::At<void*>(c.self, g_dofOuter);
    if (!pp || !outer || !(dt > 0.0f) || dt == (float)ub::kStockDt) { c.original(); return; }

    float oldAvg = c.field<float>(g_dofAvg);
    c.original();
    float newAvg = c.field<float>(g_dofAvg);
    if (newAvg == oldAvg) return; // autofocus inactive, animated, moving fast, or already at target

    float maxDist = ub::At<float>(pp, g_ppAutoMax);
    float rawHit  = ub::At<float>(outer, g_hudHitDist);
    float hitDist = rawHit < maxDist ? rawHit : maxDist + 1.0f;
    float speed   = hitDist < oldAvg ? ub::At<float>(pp, g_ppAutoDown) : ub::At<float>(pp, g_ppAutoUp);
    float exact   = DofFocusStep(oldAvg, hitDist, speed, dt);
    c.field<float>(g_dofAvg) = exact;
    ub::At<float>(pp, g_ppFocusDist) = exact;
}

bool CallAt(uintptr_t at, void* fn, const char* expect, size_t len, const char* what) {
    uint8_t b[64];
    if (len < 5 || len > sizeof b) return false;
    memset(b, 0x90, len);
    b[0] = 0xE8;
    int32_t rel = (int32_t)((uintptr_t)fn - (at + 5));
    memcpy(b + 1, &rel, 4);
    return ub::PatchBytes(at, b, expect, len, what);
}

bool Early() {
    g_motionBlurRateFix = ub::CfgBool("Graphics", "MotionBlurRateFix",   true);
    g_hudSmoothingFix   = ub::CfgBool("Graphics", "HudSmoothingRateFix", true);

    bool ok = true;
    ok &= CallAt(0x012D4660, (void*)DirSmoothSite,
        "\xF3\x0F\x10\x1D\xA8\xD7\xA9\x01\xF3\x0F\x59\xD3\xF3\x0F\x58\x15\x8C\x73\x05\x02"
        "\xF3\x0F\x59\xC3\xF3\x0F\x58\x05\x84\x73\x05\x02\xF3\x0F\x59\xCB\xF3\x0F\x58\x0D\x88\x73\x05\x02",
        44, "TdMotionBlur direction smoothing");
    ok &= CallAt(0x012D4731, (void*)AmtSmoothSite,
        "\xF3\x0F\x59\x05\x98\x37\xAC\x01\xF3\x0F\x10\x0D\x80\x73\x05\x02"
        "\xF3\x0F\x59\x0D\x9C\x81\xAE\x01\xF3\x0F\x58\xC1",
        28, "TdMotionBlur amount smoothing");
    ok &= ub::HookFn(0x01262CA0, (void*)HookReactionTimeFilter, (void**)&oReactionTimeFilter,
        "\x83\xEC\x08\x56\x8B\xF1\xF6\x46\x74\x02", 10, "TdHudEffect_ReactionTime filter");
    ok &= ub::HookFn(0x01263760, (void*)HookSaturationUpdate, (void**)&oSaturationUpdate,
        "\x0F\x57\xC0\x83\xEC\x08\x56\x8B\xF1", 9, "TdHudEffect_Saturation fade-out");
    return ok;
}

void Ready() {
    void* mgr = ub::FindObject("Class", "TdGame.TdHudEffectManager");
    void* fn  = ub::FindObject("Function", "TdGame.TdHudEffectManager.UpdateDOF");
    void* pp  = ub::FindObject("Class", "Engine.DOFAndBloomEffect");
    void* hud = ub::FindObject("Class", "TdGame.TdHUD");
    g_dofDt       = ub::FieldOffset(fn,  "DeltaTime");
    g_dofAvg      = ub::FieldOffset(mgr, "AverageFocusDistance");
    g_dofPP       = ub::FieldOffset(mgr, "DOFAndBloomPP");
    g_dofOuter    = ub::FieldOffset(mgr, "Outer");
    g_ppAutoUp    = ub::FieldOffset(pp,  "AutofocusSpeedUp");
    g_ppAutoDown  = ub::FieldOffset(pp,  "AutofocusSpeedDown");
    g_ppAutoMax   = ub::FieldOffset(pp,  "AutofocusMaxDistance");
    g_ppFocusDist = ub::FieldOffset(pp,  "FocusDistance");
    g_hudHitDist  = ub::FieldOffset(hud, "TargetingHitDistance");
    if (g_dofDt >= 0 && g_dofAvg >= 0 && g_dofPP >= 0 && g_dofOuter >= 0 &&
        g_ppAutoUp >= 0 && g_ppAutoDown >= 0 && g_ppAutoMax >= 0 && g_ppFocusDist >= 0 && g_hudHitDist >= 0) {
        ub::HookScript("TdGame.TdHudEffectManager.UpdateDOF", HookUpdateDOF);
    } else {
        ub::Log("SKIP UpdateDOF smoothing: missing fields");
    }
    ub::Log("motion_blur: blurRateFix=%d hudSmoothFix=%d", (int)g_motionBlurRateFix, (int)g_hudSmoothingFix);
}

void PreTick(float dt) {
    g_frameDt = dt;
}
} // namespace
UB_MODULE(motion_blur, "MotionBlur", Early, Ready, PreTick, nullptr);
