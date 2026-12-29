// Shorter game-thread operations, with the original tick and submission order.
// See docs/dev/LESS_WORK_GAME.md for the disassembly checks and offline comparisons.
#include "core.h"
#include <cfloat>
#include <cstring>
#include <intrin.h>

namespace less_work {
using ub::At;

// The hooks can also run during loading. No shared counters or object lifetimes.
// Only the game thread reports its counts.
struct Counts {
    unsigned blends, registrations, present;
    unsigned merges, lookups, missing, actors, clean, bounds, corners;
};
thread_local Counts counts;

// 0xFF29D0 has already calculated both weights, including the x87 subtraction.
// The two consecutive 27-float arrays use the same weights and operand order.
// Keep both multiplies rounded separately. No FMA, threshold or delayed update.
void __fastcall Blend(void* state, const float* weights) {
    ++counts.blends;
    // MSVC interchanges the operands of _mm_add_ps, changing which NaN
    // survives. Keep the old product on the left, including the last pair.
    __asm {
        mov eax, weights
        movss xmm2, [eax]
        movss xmm3, [eax + 4]
        shufps xmm2, xmm2, 0
        shufps xmm3, xmm3, 0
        mov eax, state
        add eax, 4Ch
        mov ecx, 13
    group:
        movups xmm0, [eax]
        movups xmm1, [eax + 1B0h]
        mulps xmm0, xmm2
        mulps xmm1, xmm3
        addps xmm0, xmm1
        movups [eax], xmm0
        add eax, 16
        dec ecx
        jnz group
        movq xmm0, qword ptr [eax]
        movq xmm1, qword ptr [eax + 1B0h]
        mulps xmm0, xmm2
        mulps xmm1, xmm3
        addps xmm0, xmm1
        movq qword ptr [eax], xmm0
    }
}

uintptr_t blendDone = 0xFF2AFE;
__declspec(naked) void BlendSite() {
    __asm {
        // EBX = state. Drop the three arguments of the first cdecl multiply.
        add esp, 0Ch
        lea edx, [esp + 0Ch]
        mov ecx, ebx
        call Blend
        jmp dword ptr [blendDone]   // pops EDI, ESI, EBX and returns with RET 8
    }
}

// 0x10AE833 discards the index returned by FC2240. For an existing render
// object the only operation there is AddUnique. Retain an index hint, NEVER
// a pointer. Even after removal, address reuse or collision, prove membership
// against the current list. Stock still creates the list and handles misses.
using RegisterFn = int(__fastcall*)(void*, void*, void*, void*);
RegisterFn registerEmitter = (RegisterFn)0xFC2240;
thread_local unsigned hints[1024];
void __fastcall Register(void* type, void* edx, void* source, void* emitter) {
    ++counts.registrations;
    const unsigned hash = unsigned(uintptr_t(emitter) >> 4) * 0x9E3779B9u;
    unsigned& index = hints[hash >> 22];
    if (auto* render = At<void*>(type, 0x6C)) {
        int n = At<int>(render, 0xC);
        if (n > 0 && index < unsigned(n) && At<void**>(render, 8)[index] == emitter) {
            ++counts.present;
            return;
        }
    }
    index = unsigned(registerEmitter(type, edx, source, emitter));
}

// D5CF33 merges an emitter's box into a separate local accumulator. The
// original keeps the old lane on equality and the new one on unordered.
struct Box { float lo[3], hi[3]; uint8_t valid, padding[3]; };
static_assert(sizeof(Box) == 28);
inline __m128 Select(__m128 mask, __m128 a, __m128 b) {
    return _mm_or_ps(_mm_and_ps(mask, a), _mm_andnot_ps(mask, b));
}
Box* __fastcall Merge(Box* a, void*, const Box* b) {
    ++counts.merges;
    if (!b->valid) return a;
    if (!a->valid) memcpy(a, b, sizeof(Box));
    else {
        // Keep loads aligned with stores across successive merges. Negate
        // max X so the first four lanes all use the same comparison.
        __m128 x = _mm_loadu_ps(a->lo), y = _mm_loadu_ps(b->lo);
        __m128 u = _mm_loadl_pi(_mm_setzero_ps(), (const __m64*)(a->hi + 1));
        __m128 v = _mm_loadl_pi(_mm_setzero_ps(), (const __m64*)(b->hi + 1));
        __m128 flip = _mm_set_ps(-0.f, 0, 0, 0);
        __m128 mask = _mm_cmple_ps(_mm_xor_ps(x, flip), _mm_xor_ps(y, flip));
        _mm_storeu_ps(a->lo, Select(mask, x, y));
        _mm_storel_pi((__m64*)(a->hi + 1), Select(_mm_cmple_ps(v, u), u, v));
    }
    return a;
}

// FindFunction: inline just the two calls to 80F720 and the conversion
// from index to function. No saved results, including misses. Every lookup
// sees the engine's current chains, even during relink or incremental purge.
struct Entry { unsigned name, number; void* function; int next, bucket; };
static_assert(sizeof(Entry) == 20);
inline void* Search(void* node, unsigned name, unsigned number) {
    for (; node; node = At<void*>(node, 0x3C)) {
        auto* heads = At<int*>(node, 0xA8 + 0x34);
        if (!heads) continue;
        unsigned mask = At<unsigned>(node, 0xA8 + 0x38) - 1;
        auto* entries = At<Entry*>(node, 0xA8);
        for (int i = heads[name & mask]; i != -1; i = entries[i].next) {
            const auto& e = entries[i];
            if (e.name != name || e.number != number) continue;
            if (e.function) return e.function;
            break;  // first matching key had a null value, try the parent
        }
    }
    return nullptr;
}
void* __fastcall FindFunction(void* object, void*, unsigned name, unsigned number, int global) {
    ++counts.lookups;
    auto* frame = At<void*>(object, 0x18);
    if (!global && frame)
        if (void* fn = Search(At<void*>(frame, 0x1C), name, number)) return fn;
    void* fn = Search(At<void*>(object, 0x34), name, number);
    if (!fn) ++counts.missing;
    return fn;
}

// Don't defer a matrix past even one real callback. It might move the actor
// or alter the component array. Stop inspecting at that first component
// and restart the entire original update, before any side effects.
using UpdateFn = int(__fastcall*)(void*, void*, int);
UpdateFn update;
uintptr_t localToWorld = 0xB5F1F0, emptyUpdate = 0x471990;
int __fastcall Components(void* actor, void* edx, int collisionOnly) {
    ++counts.actors;
    if (collisionOnly || ub::VT(actor, 0x190) != localToWorld)
        return update(actor, edx, collisionOnly);
    int n = At<int>(actor, 0x4C);
    auto** list = At<void**>(actor, 0x48);
    for (int i = 0; i < n; ++i) {
        auto* c = list[i];
        if (c && ((At<unsigned>(c, 0x50) & 0xD) != 1 || ub::VT(c, 0x130) != emptyUpdate))
            return update(actor, edx, collisionOnly);
    }
    ++counts.clean;
    return n > 0 ? n : 0; // EAX on the original loop exit
}

// Replace only the eight-corner loop. Keep stock center and x87 radius.
// Under round-to-nearest each signed sum is bounded by the all-positive
// sum with the SAME grouping. A corner attains that sum for each axis.
// Zero ties, non-finite values and unusual FP modes stay with the game.
bool __fastcall Extents(const float* src, const float* m, float* out) {
    ++counts.bounds;
    auto overlap = [out](const float* p, unsigned bytes) {
        return uintptr_t(out) - uintptr_t(p) < bytes || uintptr_t(p) - uintptr_t(out) < 28;
    };
    if ((_mm_getcsr() & (_MM_ROUND_MASK | _MM_MASK_MASK)) != _MM_MASK_MASK ||
        overlap(src, 28) || overlap(m, 64)) return false;
    const __m128 absMask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
    const __m128 x = _mm_and_ps(absMask, _mm_mul_ps(_mm_loadu_ps(m), _mm_set1_ps(src[3])));
    const __m128 y = _mm_and_ps(absMask, _mm_mul_ps(_mm_loadu_ps(m+4), _mm_set1_ps(src[4])));
    const __m128 z = _mm_and_ps(absMask, _mm_mul_ps(_mm_loadu_ps(m+8), _mm_set1_ps(src[5])));
    // Y adds Z and Y first. X and Z both add X and Y first.
    const __m128 xy = _mm_add_ps(_mm_add_ps(x, y), z);
    const __m128 zy = _mm_add_ps(_mm_add_ps(z, y), x);
    const __m128 sum = Select(_mm_castsi128_ps(_mm_set_epi32(0, 0, -1, 0)), zy, xy);
    // Also preserve the original translation * 0 (infinities give NaNs).
    const __m128 result = _mm_add_ps(sum, _mm_mul_ps(_mm_loadu_ps(m+12), _mm_setzero_ps()));
    __m128 ok = _mm_and_ps(_mm_cmpge_ps(result, _mm_set1_ps(FLT_MIN)), _mm_cmple_ps(result, _mm_set1_ps(FLT_MAX)));
    if ((_mm_movemask_ps(ok) & 7) != 7) return false;
    _mm_storel_pi((__m64*)(out + 3), result);
    _mm_store_ss(out + 5, _mm_movehl_ps(result, result));
    ++counts.corners;
    return true;
}

void* originalCorners;
uintptr_t radius = 0xB67812;
__declspec(naked) void CornerSite() {
    __asm {
        // ECX = source, EDX = matrix, EAX = output. No live x87 values.
        // B6780C branches back to this instruction for the second X sign.
        test edi, edi
        jnz original
        push ecx
        push edx
        push eax
        push eax
        call Extents
        test al, al
        pop eax
        pop edx
        pop ecx
        jnz done
        xorps xmm6, xmm6
    original:
        jmp dword ptr [originalCorners]
    done:
        jmp dword ptr [radius]
    }
}

bool Match(uintptr_t at, unsigned size, unsigned expected) {
    unsigned h = 2166136261u;
    for (unsigned i = 0; i < size; ++i) h = (h ^ ub::Global<uint8_t>(at + i)) * 16777619u;
    if (h == expected) return true;
    ub::Log("SKIP LessGameWork unexpected code at %08X", unsigned(at));
    return false;
}

bool blendOn, registerOn, mergeOn, findOn, componentsOn, cornersOn;
bool Early() {
    int cpu[4];
    __cpuid(cpu, 1);
    if (!(cpu[3] & (1 << 26))) return false;
    if (ub::CfgBool("FastTick", "LightBlend", true) && Match(0xFF29D0, 0x13A, 0x00DA9B50)
        && Match(0xFF1630, 0x267, 0xCD1D8BED) && Match(0xFF18A0, 0x27D, 0x2580CC02)) {
        uint8_t jump[5] = {0xE9};
        uintptr_t rel = uintptr_t(BlendSite) - 0xFF2A71;
        memcpy(jump + 1, &rel, 4);
        blendOn = ub::PatchBytes(0xFF2A6C, jump, "\xE8\xBF\xEB\xFF\xFF", 5, "light blend");
    }
    if (ub::CfgBool("FastTick", "EmitterRegistration", true) && Match(0x10AE827, 0x11, 0x830894C7)
        && Match(0xFC2240, 0x94, 0x8DB90A2A) && Match(0xFC2060, 0x89, 0x390942BF))
        registerOn = ub::PatchCall(0x10AE833, 0xFC2240, (void*)Register, "mesh emitter registration");
    if (ub::CfgBool("FastTick", "EmitterBoxMerge", true) && Match(0xD5CF20, 0x18, 0xD50D86D3)
        && Match(0x7DCB10, 0xBB, 0x05EFBB1E))
        mergeOn = ub::PatchCall(0xD5CF33, 0x7DCB10, (void*)Merge, "emitter box union");
    void* original;
    if (ub::CfgBool("FastTick", "FastFindFunction", true) && Match(0x1109010, 0xB4, 0x556C3C07)
        && Match(0x80F720, 0x6D, 0xB9DDA140))
        findOn = ub::HookFn(0x1109010, (void*)FindFunction, &original, "\x53\x8B\xD9\x8B\x4B\x18", 6, "live function lookup");
    if (ub::CfgBool("FastTick", "CleanComponents", true) && Match(0xC182B0, 0x14D, 0xC272F50D)
        && Match(localToWorld, 0x38A, 0xBB1E1368) && Match(emptyUpdate, 1, 0x460B3072))
        componentsOn = ub::HookFn(0xC182B0, (void*)Components, (void**)&update, "\x55\x8B\xEC\x83\xE4\xF0", 6, "unchanged components");
    if (ub::CfgBool("FastTick", "FastBoundsTransform", true) && Match(0xB674F0, 0x3F5, 0xBB73EB98))
        cornersOn = ub::HookFn(0xB675F2, (void*)CornerSite, &originalCorners, "\xF3\x0F\x10\x44\xBC\x14", 6, "box extents");
    ub::Log("LessGameWork LightBlend=%d EmitterRegistration=%d EmitterBoxMerge=%d FastFindFunction=%d CleanComponents=%d FastBoundsTransform=%d",
            blendOn, registerOn, mergeOn, findOn, componentsOn, cornersOn);
    return blendOn || registerOn || mergeOn || findOn || componentsOn || cornersOn;
}
void Report(float) {
    static unsigned frames, interval = 1000;
    if (++frames < interval) return;
    const auto& c = counts;
    ub::Log("LessGameWork %u game frames, light blends %u, registered %u/%u, boxes merged %u",
            frames, c.blends, c.present, c.registrations, c.merges);
    ub::Log("LessGameWork functions %u (%u missing), clean actors %u/%u, fast bounds %u/%u",
            c.lookups, c.missing, c.clean, c.actors, c.corners, c.bounds);
    counts = {};
    frames = 0;
    if (interval < 100000) interval *= 10;
}
} // namespace less_work
UB_MODULE(lessGameWork, "LessGameWork", less_work::Early, nullptr, nullptr, less_work::Report);
