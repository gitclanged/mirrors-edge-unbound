// Smoothing helpers used all over the game (FInterpTo, VInterpTo, RInterpTo) and rotator scaling.
//
// Stock: each tick moves the fraction speed*dt of what is left, which gives a different curve at every frame rate. Here the fraction
// is the one that leaves exactly what the 62 Hz game would have left after the same time.
// Rotators are whole numbers (65536 = 360 degrees). Stock cuts the fraction off every tick, so slow turns shrink or stop at high frame
// rates. Here the fraction decides how often the value is rounded up, so the average speed is exact at any rate.
#include "../core/script.h"
#include <cmath>
#include <emmintrin.h>

namespace {
float Fraction(float speed, float dt) {
    double a = (double)speed * ub::kStockDt;
    if (!(a > 0) || !(dt > 0)) return 0;
    if (a >= 1) return 1;
    return (float)-std::expm1(std::log1p(-a) * (dt / ub::kStockDt));
}
// Evenly spread rounding: over many calls the mean error is zero. Whole numbers stay as they are.
int Round(double v) {
    static uint32_t s; s += 0x9E3779B9u;
    return (int)std::floor(v + s * (1.0 / 4294967296.0));
}
int Wrap(int a) { return (int16_t)a; }

float __cdecl FInterp(const float& cur, const float& target, const float& dt, float speed) {
    if (dt == 0 || cur == target) return cur;
    float d = target - cur;
    if (d * d < 0.0001f) return target;
    return cur + d * Fraction(speed, dt);
}
float* __cdecl VInterp(float* out, const float* cur, const float* target, const float& dt, float speed) {
    float d[3] = { target[0] - cur[0], target[1] - cur[1], target[2] - cur[2] };
    float sq = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], a = dt == 0 ? 0 : sq < 0.0001f ? 1 : Fraction(speed, dt);
    float r[3]; for (int i = 0; i < 3; ++i) r[i] = a == 1 ? target[i] : cur[i] + d[i] * a;
    out[0] = r[0]; out[1] = r[1]; out[2] = r[2];
    return out;
}
int* __cdecl RInterp(int* out, const int* cur, const int* target, const float& dt, float speed) {
    if (dt == 0 || (cur[0] == target[0] && cur[1] == target[1] && cur[2] == target[2])) {
        int c[3] = { cur[0], cur[1], cur[2] }; out[0] = c[0]; out[1] = c[1]; out[2] = c[2]; return out;
    }
    float a = Fraction(speed, dt); int r[3];
    for (int i = 0; i < 3; ++i) r[i] = Wrap(cur[i] + Round((double)Wrap(target[i] - cur[i]) * a));
    out[0] = r[0]; out[1] = r[1]; out[2] = r[2];
    return out;
}

// ---- script operators Rotator * float and Rotator / float
using Native_t = void(__fastcall*)(void*, void*, ub::Frame*, void*);
void Step(ub::Frame* f, void* out) { uint8_t op = *f->code++; ub::Global<Native_t>(0x20504E0 + 4 * op)(f->object, nullptr, f, out); }
void EndParams(ub::Frame* f) { f->code++; if (*f->code == 0x41) Step(f, nullptr); }
void __fastcall MulRotFloat(void*, void*, ub::Frame* f, void* result) {
    int r[3] = {}; float b = 0; Step(f, r); Step(f, &b); EndParams(f);
    for (int i = 0; i < 3; ++i) ((int*)result)[i] = Round((double)r[i] * b);
}
Native_t oDiv;
void __fastcall DivRotFloat(void* self, void* edx, ub::Frame* f, void* result) {
    uint8_t* start = f->code; int r[3] = {}; float b = 0; Step(f, r); Step(f, &b);
    if (b == 0) { f->code = start; return oDiv(self, edx, f, result); }              // let the game report it
    EndParams(f);
    for (int i = 0; i < 3; ++i) ((int*)result)[i] = Round((double)r[i] / b);
}

bool Early() {
    void* o;
    bool ok = ub::HookFn(0x1171A70, (void*)FInterp, &o, "\x51\x8B\x44\x24\x10\xF3\x0F\x10\x00", 9, "FInterpTo");
    ok &= ub::HookFn(0x1171800, (void*)VInterp, &o, "\x8B\x44\x24\x10\xF3\x0F\x10\x08\x0F\x57\xC0", 11, "VInterpTo");
    ok &= ub::HookFn(0x1171940, (void*)RInterp, &o, "\x8B\x44\x24\x10\xF3\x0F\x10\x00\x0F\x57\xC9", 11, "RInterpTo");
    ok &= ub::HookFn(0x1145F50, (void*)MulRotFloat, &o, "\x83\xEC\x10\x56\x8B\x74\x24\x18\x8B\x46\x0C", 11, "Rotator * float");
    ok &= ub::HookFn(0x11460F0, (void*)DivRotFloat, (void**)&oDiv, "\x83\xEC\x10\x56\x8B\x74\x24\x18\x8B\x46\x0C", 11, "Rotator / float");
    return ok;
}
} // namespace
UB_MODULE(interp, "Smoothing", Early, nullptr, nullptr, nullptr);
