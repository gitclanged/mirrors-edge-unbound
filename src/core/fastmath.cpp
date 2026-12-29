// Replaces hot engine math with equivalents that give the same answer faster.
#include "core.h"
#include "fast_rotator.h"

static void* oRotator;
static int* __fastcall Rotator(const float* m, void*, int* out) { ub::MatrixToRotator(m, out); return out; }     // FMatrix::Rotator, ret 4
static bool Install() { return ub::HookFn(0x116F0A0, (void*)Rotator, &oRotator, "\x55\x8B\xEC\x83\xE4\xF0\x83\xEC\x6C", 9, "matrix to rotation"); }
UB_MODULE(fastMath, "FastMath", Install, nullptr, nullptr, nullptr);
