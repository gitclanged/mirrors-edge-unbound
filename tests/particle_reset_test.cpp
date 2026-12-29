// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#include "../src/render/particle_reset.cpp"

namespace ub {
bool dxvk;
int attempts;
bool UsingDxvk() { return dxvk; }
bool PatchBytes(uintptr_t at, const void* bytes, const void* expected, size_t n, const char*) {
    if (memcmp((void*)at, expected, n)) return false;
    ++attempts;
    memcpy((void*)at, bytes, n);
    return true;
}
bool PatchCall(uintptr_t at, uintptr_t expected, void* fn, const char*) {
    CHECK(*(BYTE*)at == 0xE8 && at + 5 + *(uintptr_t*)(at + 1) == expected);
    ++attempts;
    game::Call(at, fn);
    return true;
}
bool HookSlot(uintptr_t vt, unsigned off, uintptr_t expected, void* fn, void** old, const char*) {
    CHECK(off == 64 && *(uintptr_t*)(vt + 64) == expected);
    *old = *(void**)(vt + 64);
    *(void**)(vt + 64) = fn;
    return true;
}
}

namespace {
int live, uploads, resets;
UINT lastSlot, lastStride;
VB* last;
struct FakeVB {
    void** vt;
    UINT size;
    BYTE bytes[8192];
};
ULONG WINAPI FreeVB(FakeVB* vb) { delete vb; --live; return 0; }
HRESULT WINAPI MapVB(FakeVB* vb, UINT offset, UINT size, void** data, DWORD flags) {
    CHECK(!offset && size <= vb->size && flags == D3DLOCK_DISCARD);
    ++uploads;
    *data = vb->bytes;
    return D3D_OK;
}
HRESULT WINAPI UnmapVB(FakeVB*) { return D3D_OK; }
HRESULT WINAPI Create(Device*, UINT size, DWORD usage, DWORD fvf, D3DPOOL pool, VB** out, HANDLE* shared) {
    CHECK(size <= 8192 && usage == (D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY) && pool == D3DPOOL_DEFAULT && !fvf && !shared);
    static void* vt[14]{};
    vt[2] = FreeVB;
    vt[11] = MapVB;
    vt[12] = UnmapVB;
    auto vb = new FakeVB;
    vb->vt = vt;
    vb->size = size;
    ++live;
    *out = (VB*)vb;
    return D3D_OK;
}
HRESULT WINAPI Source(Device*, UINT slot, VB* vb, UINT off, UINT stride) {
    CHECK(!off);
    lastSlot = slot;
    lastStride = stride;
    last = vb;
    return D3D_OK;
}
HRESULT WINAPI Freq(Device*, UINT, UINT) { return D3D_OK; }
HRESULT WINAPI ResetDevice(Device*, D3DPRESENT_PARAMETERS*) {
    CHECK(!live);
    ++resets;
    return D3D_OK;
}
void Exercise() {
    void* vt[103]{};
    vt[16] = ResetDevice;
    vt[26] = Create;
    vt[100] = Source;
    vt[102] = Freq;
    void** table = vt;
    auto dev = (Device*)&table;
    Device* rhi[] = {nullptr,nullptr,nullptr,nullptr,dev};
    auto set = (void(__thiscall*)(void*, UINT, uintptr_t, UINT, int, int, UINT))0x18BA1B0;
    auto lock = (BYTE*(__thiscall*)(void*, uintptr_t, UINT, UINT, int))0x18B7260;
    auto unlock = (void(__thiscall*)(void*, uintptr_t))0x18B72D0;
    auto release = (void(__thiscall*)(void*, uintptr_t))0x18B0B60;
    uintptr_t a, b;
    CHECK(Allocate(&a, 960, nullptr, 1) == &a);
    Allocate(&b, 6144, nullptr, 1);
    BYTE* p = lock(rhi, a, 0, 960, 0);
    CHECK(p && !(uintptr_t(p) & 15));
    memset(p, 0x35, 960);
    unlock(rhi, a);
    set(rhi, 3, a, 48, 1, 0, 20);
    CHECK(last && lastSlot == 3 && lastStride == 48 && live == 1 && uploads == 1);
    CHECK(!memcmp(p, ((FakeVB*)last)->bytes, 960));
    VB* previous = last;
    set(rhi, 3, a, 48, 1, 0, 20);
    CHECK(previous == last && uploads == 1);
    set(rhi, 4, a, 48, 1, 0, 20);
    CHECK(previous != last && live == 2 && uploads == 2);
    p = lock(rhi, a, 0, 960, 0);
    p[0] = 17;
    unlock(rhi, a);
    set(rhi, 3, a, 48, 1, 0, 20);
    CHECK(previous == last && uploads == 3 && ((FakeVB*)last)->bytes[0] == 17);
    // Ordinary buffers and null bindings pass through unchanged.
    set(rhi, 2, uintptr_t(previous) + 4, 16, 0, 0, 1);
    CHECK(previous == last && lastStride == 16 && uploads == 3);
    set(rhi, 2, 0, 48, 0, 0, 1);
    CHECK(!last);
    BYTE* q = lock(rhi, b, 0, 6144, 0);
    memset(q, 0x5A, 6144);
    unlock(rhi, b);
    set(rhi, 3, b, 48, 1, 0, 128);
    CHECK(live == 2 && uploads == 4 && !memcmp(q, ((FakeVB*)last)->bytes, 6144));
    p = lock(rhi, a, 0, 960, 0);
    dev->Reset(nullptr);
    CHECK(!live && resets == 1);
    memset(p, 0xAB, 960);
    unlock(rhi, a);
    set(rhi, 3, a, 48, 1, 0, 20);
    CHECK(live == 1 && !memcmp(p, ((FakeVB*)last)->bytes, 960));
    release(rhi, a);
    release(rhi, b);
    dev->Reset(nullptr);
    CHECK(!live && resets == 2);
}

// The new buffers after a reset hold as many particles as the pool says they do.
UINT made;
void __fastcall Make(void*, void*, UINT count) { made = count; }
void Refilled() {
    *(BYTE*)0xD9C200 = 0xE9;
    *(uintptr_t*)0xD9C201 = uintptr_t(Make) - 0xD9C205;
    auto after = (void(__thiscall*)(void*))0xD9C420;                        // the game's own InitDynamicRHI, with its lock
    alignas(8) char pool[0x60]{};
    *(void**)0x1A8B148 = (void*)TryEnterCriticalSection;
    *(void**)0x1A8B144 = (void*)EnterCriticalSection;
    *(void**)0x1A8B14C = (void*)LeaveCriticalSection;
    InitializeCriticalSection((CRITICAL_SECTION*)(pool + 0x38));
    const UINT sizes[] = {0, 20, 32, 82, 500};
    for (UINT known : sizes) {
        *(UINT*)(pool + 0x14) = known;
        after(pool);
        CHECK(made == (known > 32 ? known : 32) && *(UINT*)(pool + 0x14) == known);
    }
}
}

int main() {
    game::Load();
    Ready();
    CHECK(!ub::attempts);
    ub::dxvk = true;
    auto guard = [](uintptr_t at, int n) {
        for (int i = 0; i < n; ++i) {
            ((BYTE*)at)[i] ^= 1;
            Ready();
            ((BYTE*)at)[i] ^= 1;
            CHECK(!ub::attempts);
        }
    };
    guard(0xD9C439, 12);
    guard(0xD9E575, 5);
    guard(0xD958EB, 11);
    guard(0xD9E66F, 21);
    guard(0x18BA1BC, 26);
    guard(0x18BA1D6, 8);
    Ready();
    CHECK(ub::attempts == 4);
    Exercise();
    Refilled();
    puts("DXVK particle pool and direct fallback, RHI bind, resize, locked reset and byte guards passed");
}
