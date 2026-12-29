// Game-thread CPU optimizations for high frame rates. docs/dev/GAME_THREAD.md has the measurements. The memory manager is in heap.cpp.
//
//  1. AVX2+FMA FMatrix::operator* (0x4465B0) and SIMD FMatrix::Inverse (0x44A940, replacing D3DXMatrixInverse).
//  2. Texture streaming scan (FStreamingManagerTexture::UpdateResourceStreaming 0xB2E670) at the stock 62 Hz.
//  3. Fast UnrealScript native dispatch in UObject::CallFunction (0x114A7E0) and lean UObject::ProcessInternal (0x1148D50).
//  4. Poses of characters nobody sees (SkeletalMeshComponent::Tick -> UpdateSkelPose 0xD24DA2) at the stock 62 Hz.
#include "script.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <immintrin.h>
#include <intrin.h>

namespace fast_tick {

// ---- CPU feature detection (checked once at startup; AVX2/FMA paths live in noinline functions)
struct CpuCaps {
    bool sse41 = false;
    bool avx2Fma = false;
};
inline CpuCaps DetectCpu() {
    CpuCaps c;
    int info[4] = {};
    __cpuid(info, 0);
    int maxLeaf = info[0];
    if (maxLeaf >= 1) {
        __cpuid(info, 1);
        c.sse41 = (info[2] & (1 << 19)) != 0;
        bool osxsave = (info[2] & (1 << 27)) != 0;
        bool avx = (info[2] & (1 << 28)) != 0;
        bool fma = (info[2] & (1 << 12)) != 0;
        if (osxsave && avx && fma && maxLeaf >= 7) {
            unsigned long long xcr0 = _xgetbv(0);
            if ((xcr0 & 6ULL) == 6ULL) {
                int ext[4] = {};
                __cpuidex(ext, 7, 0);
                c.avx2Fma = (ext[1] & (1 << 5)) != 0;
            }
        }
    }
    return c;
}

// ============================================================================
// 1. Matrix math (tested against 1M+ random & edge inputs)
// ============================================================================

// ---- FUN_004465b0: FMatrix::operator*(const FMatrix&)
// 128-bit VEX/FMA only (never dirties upper YMM, zero vzeroupper needed, zero stack spills, alias-safe).
static __declspec(noinline) float* __fastcall MulMatrixAVX2(const float* a, void*, float* out, const float* b) {
    __m128 b0 = _mm_loadu_ps(b + 0);
    const __m128 b1 = _mm_loadu_ps(b + 4);
    const __m128 b2 = _mm_loadu_ps(b + 8);
    const __m128 b3 = _mm_loadu_ps(b + 12);

    __m128 r0 = _mm_mul_ps(_mm_broadcast_ss(a + 0), b0);
    r0 = _mm_fmadd_ps(_mm_broadcast_ss(a + 1), b1, r0);
    r0 = _mm_fmadd_ps(_mm_broadcast_ss(a + 2), b2, r0);
    r0 = _mm_fmadd_ps(_mm_broadcast_ss(a + 3), b3, r0);

    __m128 r1 = _mm_mul_ps(_mm_broadcast_ss(a + 4), b0);
    r1 = _mm_fmadd_ps(_mm_broadcast_ss(a + 5), b1, r1);
    r1 = _mm_fmadd_ps(_mm_broadcast_ss(a + 6), b2, r1);
    r1 = _mm_fmadd_ps(_mm_broadcast_ss(a + 7), b3, r1);

    __m128 r2 = _mm_mul_ps(_mm_broadcast_ss(a + 8), b0);
    r2 = _mm_fmadd_ps(_mm_broadcast_ss(a + 9), b1, r2);
    r2 = _mm_fmadd_ps(_mm_broadcast_ss(a + 10), b2, r2);
    r2 = _mm_fmadd_ps(_mm_broadcast_ss(a + 11), b3, r2);

    // Reuse b0 register for row 3 so all 8 XMM registers suffice with zero spills.
    b0 = _mm_mul_ps(_mm_broadcast_ss(a + 12), b0);
    b0 = _mm_fmadd_ps(_mm_broadcast_ss(a + 13), b1, b0);
    b0 = _mm_fmadd_ps(_mm_broadcast_ss(a + 14), b2, b0);
    b0 = _mm_fmadd_ps(_mm_broadcast_ss(a + 15), b3, b0);

    _mm_storeu_ps(out + 0, r0);
    _mm_storeu_ps(out + 4, r1);
    _mm_storeu_ps(out + 8, r2);
    _mm_storeu_ps(out + 12, b0);
    return out;
}

// ---- FUN_0044a940: FMatrix::Inverse (replaces d3dx10_35!D3DXMatrixInverse)
// Returns true on success; returns false on singular/non-finite matrix so caller falls back to stock.
inline __m128 Mat2Mul(__m128 a, __m128 b) {
    return _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(a, a, 0xA0), _mm_shuffle_ps(b, b, 0x44)),
                      _mm_mul_ps(_mm_shuffle_ps(a, a, 0xF5), _mm_shuffle_ps(b, b, 0xEE)));
}
inline __m128 Mat2AdjMul(__m128 a, __m128 b) {
    return _mm_sub_ps(_mm_mul_ps(_mm_shuffle_ps(a, a, 0x0F), b),
                      _mm_mul_ps(_mm_shuffle_ps(a, a, 0xA5), _mm_shuffle_ps(b, b, 0x4E)));
}
inline __m128 Mat2MulAdj(__m128 a, __m128 b) {
    return _mm_sub_ps(_mm_mul_ps(a, _mm_shuffle_ps(b, b, 0x33)),
                      _mm_mul_ps(_mm_shuffle_ps(a, a, 0xB1), _mm_shuffle_ps(b, b, 0x66)));
}

static __declspec(noinline) bool InvertMatrix4x4SSE2(const float* m, float* out) {
    // Fast path for affine transforms (col 3 == (0,0,0,1)): ~99.9% of bone and actor matrices.
    if (m[3] == 0.0f && m[7] == 0.0f && m[11] == 0.0f && m[15] == 1.0f) {
        const __m128 r0 = _mm_loadu_ps(m + 0);
        const __m128 r1 = _mm_loadu_ps(m + 4);
        const __m128 r2 = _mm_loadu_ps(m + 8);
        const __m128 r3 = _mm_loadu_ps(m + 12);
        auto cross3 = [](__m128 a, __m128 b) {
            return _mm_sub_ps(
                _mm_mul_ps(_mm_shuffle_ps(a, a, _MM_SHUFFLE(3, 0, 2, 1)), _mm_shuffle_ps(b, b, _MM_SHUFFLE(3, 1, 0, 2))),
                _mm_mul_ps(_mm_shuffle_ps(a, a, _MM_SHUFFLE(3, 1, 0, 2)), _mm_shuffle_ps(b, b, _MM_SHUFFLE(3, 0, 2, 1))));
        };
        const __m128 c0 = cross3(r1, r2);
        const __m128 c1 = cross3(r2, r0);
        const __m128 c2 = cross3(r0, r1);
        const __m128 p = _mm_mul_ps(r0, c0);
        const float det = _mm_cvtss_f32(_mm_add_ss(_mm_add_ss(p, _mm_shuffle_ps(p, p, 0x55)), _mm_shuffle_ps(p, p, 0xAA)));
        if (!(std::fabs(det) > 1e-18f) || !std::isfinite(det)) return false;
        const __m128 invDet = _mm_set1_ps(1.0f / det);
        __m128 t0 = _mm_unpacklo_ps(c0, c1);
        __m128 t1 = _mm_unpackhi_ps(c0, c1);
        const __m128 zero = _mm_setzero_ps();
        __m128 o0 = _mm_mul_ps(_mm_movelh_ps(t0, _mm_unpacklo_ps(c2, zero)), invDet);
        __m128 o1 = _mm_mul_ps(_mm_movehl_ps(_mm_unpacklo_ps(c2, zero), t0), invDet);
        __m128 o2 = _mm_mul_ps(_mm_movelh_ps(t1, _mm_unpackhi_ps(c2, zero)), invDet);
        // Zero lane 3 cleanly
        const __m128 mask3 = _mm_castsi128_ps(_mm_setr_epi32(-1, -1, -1, 0));
        o0 = _mm_and_ps(o0, mask3);
        o1 = _mm_and_ps(o1, mask3);
        o2 = _mm_and_ps(o2, mask3);
        __m128 negT = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(r3, r3, 0x00), o0),
                                 _mm_mul_ps(_mm_shuffle_ps(r3, r3, 0x55), o1));
        negT = _mm_add_ps(negT, _mm_mul_ps(_mm_shuffle_ps(r3, r3, 0xAA), o2));
        __m128 o3 = _mm_sub_ps(_mm_setr_ps(0.0f, 0.0f, 0.0f, 1.0f), negT);
        _mm_storeu_ps(out + 0, o0);
        _mm_storeu_ps(out + 4, o1);
        _mm_storeu_ps(out + 8, o2);
        _mm_storeu_ps(out + 12, o3);
        return true;
    }

    // General 4x4 blockwise 2x2 submatrix inverse (Eric Zhang / Intel SSE).
    const __m128 r0 = _mm_loadu_ps(m + 0);
    const __m128 r1 = _mm_loadu_ps(m + 4);
    const __m128 r2 = _mm_loadu_ps(m + 8);
    const __m128 r3 = _mm_loadu_ps(m + 12);

    const __m128 A = _mm_movelh_ps(r0, r1);
    const __m128 B = _mm_movehl_ps(r1, r0);
    const __m128 C = _mm_movelh_ps(r2, r3);
    const __m128 D = _mm_movehl_ps(r3, r2);

    const __m128 detSub = _mm_sub_ps(
        _mm_mul_ps(_mm_shuffle_ps(r0, r2, 0x88), _mm_shuffle_ps(r1, r3, 0xDD)),
        _mm_mul_ps(_mm_shuffle_ps(r0, r2, 0xDD), _mm_shuffle_ps(r1, r3, 0x88)));
    const __m128 detA = _mm_shuffle_ps(detSub, detSub, 0x00);
    const __m128 detB = _mm_shuffle_ps(detSub, detSub, 0x55);
    const __m128 detC = _mm_shuffle_ps(detSub, detSub, 0xAA);
    const __m128 detD = _mm_shuffle_ps(detSub, detSub, 0xFF);

    const __m128 D_C = Mat2AdjMul(D, C);
    const __m128 A_B = Mat2AdjMul(A, B);
    __m128 X = _mm_sub_ps(_mm_mul_ps(detD, A), Mat2Mul(B, D_C));
    __m128 W = _mm_sub_ps(_mm_mul_ps(detA, D), Mat2Mul(C, A_B));
    __m128 Y = _mm_sub_ps(_mm_mul_ps(detB, C), Mat2MulAdj(D, A_B));
    __m128 Z = _mm_sub_ps(_mm_mul_ps(detC, B), Mat2MulAdj(A, D_C));

    __m128 tr = _mm_mul_ps(A_B, _mm_shuffle_ps(D_C, D_C, 0xD8));
    tr = _mm_add_ps(tr, _mm_shuffle_ps(tr, tr, 0xB1));
    tr = _mm_add_ps(tr, _mm_shuffle_ps(tr, tr, 0x4E));
    const __m128 detM = _mm_sub_ps(_mm_add_ps(_mm_mul_ps(detA, detD), _mm_mul_ps(detB, detC)), tr);
    const float det = _mm_cvtss_f32(detM);
    if (!(std::fabs(det) > 1e-18f) || !std::isfinite(det)) return false;

    const __m128 adjSign = _mm_setr_ps(1.0f, -1.0f, -1.0f, 1.0f);
    const __m128 rDetM = _mm_div_ps(adjSign, detM);
    X = _mm_mul_ps(X, rDetM);
    Y = _mm_mul_ps(Y, rDetM);
    Z = _mm_mul_ps(Z, rDetM);
    W = _mm_mul_ps(W, rDetM);

    _mm_storeu_ps(out + 0,  _mm_shuffle_ps(X, Y, 0x77));
    _mm_storeu_ps(out + 4,  _mm_shuffle_ps(X, Y, 0x22));
    _mm_storeu_ps(out + 8,  _mm_shuffle_ps(Z, W, 0x77));
    _mm_storeu_ps(out + 12, _mm_shuffle_ps(Z, W, 0x22));
    return true;
}

// ============================================================================
// 2. Work that the original does once per frame, at the stock 62 times a second on average for any frame rate above that
// ============================================================================
struct Cadence { double phase = 0, since = 0; };                    // time towards the next turn, time since the last one
inline bool StepAtStockRate(Cadence& c, float dt, bool forceNow, float& outDt) {
    const double step = dt > 0.0f ? (double)dt : 0.0;
    c.since += step;
    c.phase += step;
    const bool due = c.phase + 1e-7 >= ub::kStockDt;
    if (!due && !forceNow && step > 0.0) return false;
    // Keep what is left over. Starting from zero again would give 36 turns a second at 72 FPS.
    c.phase = due && !forceNow ? std::fmod(c.phase, ub::kStockDt) : 0.0;
    if (c.phase + 1e-7 >= ub::kStockDt) c.phase = 0.0;
    outDt = (float)c.since;
    c.since = 0.0;
    return true;
}
// Is it this unseen component's turn? Two of them can share a slot. The one that finds the other's entry goes now: if each only reset the clock,
// neither would ever be due.
struct SkelSlot { const void* comp; Cadence time; };
inline bool PoseDue(SkelSlot (&slots)[1024], uint32_t id, const void* comp, float dt, bool unseen) {
    SkelSlot& slot = slots[id & 1023u];
    const bool mine = slot.comp == comp;
    if (!mine) slot = { comp, {} };
    float since;                                                    // unused: the step only turns this frame's root motion into a speed
    return StepAtStockRate(slot.time, dt, !(mine && unseen), since);
}

} // namespace fast_tick

// ============================================================================
// 3. Engine hooks & module registration
// ============================================================================
namespace {
// ---- FMatrix::Inverse hook (0x44A940)
using InvFn = float*(__fastcall*)(const float*, void*, float*);
InvFn oInverse;
float* __fastcall HookInverse(const float* m, void* edx, float* out) {
    if (fast_tick::InvertMatrix4x4SSE2(m, out)) return out;
    return oInverse(m, edx, out);
}

// ---- FStreamingManagerTexture::UpdateResourceStreaming (0xB2E670)
using StreamFn = void(__fastcall*)(char*, void*, float);
StreamFn oStreamUpdate;
fast_tick::Cadence g_streamTime;
void*  g_streamWorld;
void __fastcall HookStreamUpdate(char* self, void* edx, float dt) {
    void* world = ub::Global<void*>(0x1FFBCA4);
    bool force = (world != g_streamWorld) || (ub::At<int>(self, 0x28) != 0);
    g_streamWorld = world;
    float passDt = 0.0f;
    if (!fast_tick::StepAtStockRate(g_streamTime, dt, force, passDt)) return;
    oStreamUpdate(self, edx, passDt);
}

// ---- UnrealScript VM: UObject::CallFunction (0x114A7E0) & UObject::ProcessInternal (0x1148D50)
using CallFn = void(__fastcall*)(void*, void*, ub::Frame*, void*, char*);
using NativeFn = void(__fastcall*)(void*, void*, ub::Frame*, void*);
CallFn   oCallFunction;
NativeFn oProcessInternal;

void __fastcall HookCallFunction(void* self, void* edx, ub::Frame* stack, void* result, char* fn) {
    // Fast native path: skip the 1080-byte stack frame, SEH registration, and security cookie.
    if (ub::At<uint16_t>(fn, 0x94) != 0) {
        ub::At<NativeFn>(fn, 0xAC)(self, nullptr, stack, result);
        ub::Global<uint32_t>(0x201872C) &= ~2u;
        return;
    }
    if ((ub::At<uint32_t>(fn, 0x90) & 0x400u) && ub::VT(self, 0x100) == 0x113F310) {
        ub::At<NativeFn>(fn, 0xAC)(self, nullptr, stack, result);
        ub::Global<uint32_t>(0x201872C) &= ~2u;
        return;
    }
    oCallFunction(self, edx, stack, result, fn);
}

inline bool IsStandaloneLocalActor(const char* actor) {
    if ((ub::At<uint8_t>(actor, 0x3C) & 0x40u) || (ub::At<uint32_t>(actor, 0x0C) & 0x20000000u)) return true;
    if (ub::At<uint8_t>(actor, 0x6A) < 2) return false;
    void* world = ub::Global<void*>(0x1FFBCA4);
    if (!world || ub::At<void*>(world, 0x118) != nullptr) return false;
    const char* wi = ub::At<const char*>(actor, 0x9C);
    return wi && ub::At<uint8_t>(wi, 0xC9C) == 0;
}

static void ZeroScriptReturn(void* fn, void* result) {
    void* retProp = ((void*(__fastcall*)(void*, void*))0x10FBC40)(fn, nullptr);
    if (!retProp) return;
    if (ub::At<uint32_t>(retProp, 0x4C) & 0x400000u)
        ((void(__fastcall*)(void*, void*, void*))ub::VT(retProp, 0x160))(retProp, nullptr, result);
    memset(result, 0, (size_t)ub::At<int>(retProp, 0x48) * (size_t)ub::At<int>(retProp, 0x44));
}

void __fastcall HookProcessInternal(void* self, void* edx, ub::Frame* f, void* result) {
    char* fn = (char*)f->node;
    if (ub::At<int>(fn, 4) == -1) return oProcessInternal(self, edx, f, result);
    uintptr_t vf100 = ub::VT(self, 0x100);
    if (vf100 != 0x113F310) {
        bool remote = false;
        if (vf100 == 0xEF8DC0) {
            if (!(ub::At<uint32_t>(fn, 0x90) & 0x2000u) && !IsStandaloneLocalActor((const char*)self))
                remote = ((int(__fastcall*)(void*, void*, void*, void*, void*))vf100)(self, nullptr, fn, f->locals, nullptr) != 0;
        } else {
            remote = ((int(__fastcall*)(void*, void*, void*, void*, void*))vf100)(self, nullptr, fn, f->locals, nullptr) != 0;
        }
        if (remote) { ZeroScriptReturn(fn, result); return; }
    }

    uint32_t probe = ub::At<uint32_t>(fn, 0x2C) - 300u;
    if (probe <= 63u) {
        char* sf = ub::At<char*>(self, 0x18);
        if (sf && (ub::At<uint64_t>(sf, 0x20) & (1ULL << probe)) == 0) {
            ZeroScriptReturn(fn, result);
            return;
        }
    }

    uint32_t singular = ub::At<uint32_t>(fn, 0x90) & 0x20u;
    if (singular) {
        uint32_t& objFlags = ub::At<uint32_t>(self, 8);
        if (objFlags & 2u) { ZeroScriptReturn(fn, result); return; }
        objFlags |= 2u;
    }

    auto* natives = (NativeFn*)0x20504E0;
    alignas(16) uint8_t buf[64];
    while (*f->code != 0x04) {
        uint8_t op = *f->code++;
        natives[op](f->object, nullptr, f, buf);
    }
    ++f->code;
    uint8_t retOp = *f->code++;
    natives[retOp](f->object, nullptr, f, result);
    if (*f->code == 0x41) {
        ++f->code;
        natives[0x41](f->object, nullptr, f, result);
    }
    if (singular) ub::At<uint32_t>(self, 8) &= ~2u;
}

// ---- Offscreen skeletal pose throttling (SkeletalMeshComponent::Tick -> UpdateSkelPose 0xD24DA2)
fast_tick::SkelSlot g_skelSlots[1024];
void* g_playerPawnClass;

void __fastcall HookUpdateSkelPose(char* comp, void* edx, float dt, int param2) {
    auto updatePose = (void(__fastcall*)(void*, void*, float, int))0xD235C0;
    bool canThrottle = false;
    if (dt > 0.0f && dt < (float)ub::kStockDt && g_playerPawnClass) {
        char* world = ub::Global<char*>(0x1FFBCA4);
        char* level = world ? ub::At<char*>(world, 0x50) : nullptr;
        char** actors = level ? ub::At<char**>(level, 0x3C) : nullptr;
        char* wi = actors ? actors[0] : nullptr;
        if (wi) {
            float sinceRender = ub::At<float>(wi, 0xC34) - ub::At<float>(comp, 0x1B0);
            void* owner = ub::At<void*>(comp, 0x4C);
            uint32_t visFlags = ub::At<uint32_t>(comp, 0xFC);
            uint32_t skelFlags = ub::At<uint32_t>(comp, 0x314);
            bool playerRelated = (owner && ub::IsA(owner, g_playerPawnClass)) || ((visFlags & 0xC10u) != 0);
            bool noRootMotion = ub::At<uint8_t>(comp, 0x43C) == 2 && ub::At<uint8_t>(comp, 0x43E) == 2 && ub::At<uint8_t>(comp, 0x444) == 0;
            bool noPhysCloth = ub::At<void*>(comp, 0x35C) == nullptr &&
                (ub::At<void*>(comp, 0x22C) == nullptr || (ub::At<float>(comp, 0x230) == 0.0f && (skelFlags & 0xC00u) == 0));
            bool stableLod = ub::At<int>(comp, 0x2D0) == ub::At<int>(comp, 0x2D4) && ub::At<int>(comp, 0x300) != 0;
            if (sinceRender > 0.25f && !playerRelated && noRootMotion && noPhysCloth && stableLod)
                canThrottle = true;
        }
    }

    if (fast_tick::PoseDue(g_skelSlots, ub::At<uint32_t>(comp, 4), comp, dt, canThrottle)) updatePose(comp, edx, dt, param2);
}

void* oMulMat;

bool Early() {
    fast_tick::CpuCaps cpu = fast_tick::DetectCpu();
    ub::Log("fast_tick: CPU SSE4.1=%d AVX2+FMA=%d", cpu.sse41 ? 1 : 0, cpu.avx2Fma ? 1 : 0);

    bool ok = true;
    if (ub::CfgBool("FastTick", "MatrixMath", true)) {
        if (cpu.avx2Fma) {
            ok &= ub::HookFn(0x4465B0, (void*)fast_tick::MulMatrixAVX2, &oMulMat,
                "\x55\x8B\xEC\x83\xE4\xF0\x83\xEC\x40", 9, "FMatrix::operator* AVX2");
        }
        ok &= ub::HookFn(0x44A940, (void*)HookInverse, (void**)&oInverse,
            "\x55\x8B\xEC\x83\xE4\xF0\x83\xEC\x0C", 9, "FMatrix::Inverse");
    }

    if (ub::CfgBool("FastTick", "TextureStreamingRate", true)) {
        ok &= ub::HookFn(0xB2E670, (void*)HookStreamUpdate, (void**)&oStreamUpdate,
            "\x83\xEC\x3C\x56\x57\x8B\xF9", 7, "texture streaming rate");
    }

    if (ub::CfgBool("FastTick", "ScriptVM", true)) {
        ok &= ub::HookFn(0x114A7E0, (void*)HookCallFunction, (void**)&oCallFunction,
            "\x55\x8D\xAC\x24\xFC\xFB\xFF\xFF", 8, "UObject::CallFunction");
        ok &= ub::HookFn(0x1148D50, (void*)HookProcessInternal, (void**)&oProcessInternal,
            "\x83\xEC\x58\xA1\xA0\x8A\xF7\x01", 8, "UObject::ProcessInternal");
    }

    if (ub::CfgBool("FastTick", "OffscreenSkelRate", true)) {
        ok &= ub::PatchCall(0xD24DA2, 0xD235C0, (void*)HookUpdateSkelPose, "offscreen skeletal pose");
    }

    return ok;
}

void Ready() {
    g_playerPawnClass = ub::FindObject("Class", "TdGame.TdPlayerPawn");
}
} // namespace

UB_MODULE(fastTick, "FastTick", Early, Ready, nullptr, nullptr);
