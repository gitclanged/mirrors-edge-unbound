// Mesh particles keep two instance streams locked across Reset. The RHI
// owns their writable bytes, while the device only sees disposable uploads.
// No pointers into a lost device, and no managed-buffer upload on each draw.
#include "../core/core.h"
#include <d3d9.h>
#include <new>

namespace {
using VB = IDirect3DVertexBuffer9;
using Device = IDirect3DDevice9;

// Only the particle pool and the direct fallback get this RHI handle.
// UE's D3D9 backend holds VB+4, calls GetDesc, Lock, Unlock, AddRef and
// Release, then passes VB to SetStreamSource. Never pass this object to the device.
struct Instances final : VB {
    LONG refs = 1;
    UINT size;
    UINT uploaded = 0;
    explicit Instances(UINT n) : size(n) {}
    BYTE* Data() { return reinterpret_cast<BYTE*>(this) + 16; }

    ULONG WINAPI AddRef() override { return InterlockedIncrement(&refs); }
    ULONG WINAPI Release() override {
        LONG n = InterlockedDecrement(&refs);
        if (!n) { this->~Instances(); _aligned_free(this); }
        return n;
    }
    HRESULT WINAPI GetDesc(D3DVERTEXBUFFER_DESC* d) override {
        if (!d) return D3DERR_INVALIDCALL;
        *d = {D3DFMT_VERTEXDATA, D3DRTYPE_VERTEXBUFFER, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, D3DPOOL_DEFAULT, size, 0};
        return D3D_OK;
    }
    HRESULT WINAPI Lock(UINT offset, UINT n, void** p, DWORD) override {
        if (!p || offset > size || n > size - offset) return D3DERR_INVALIDCALL;
        uploaded = 0;
        *p = Data() + offset;
        return D3D_OK;
    }
    HRESULT WINAPI Unlock() override { uploaded = 0; return D3D_OK; }
    D3DRESOURCETYPE WINAPI GetType() override { return D3DRTYPE_VERTEXBUFFER; }
    HRESULT WINAPI QueryInterface(REFIID, void** p) override { if (p) *p = nullptr; return E_NOINTERFACE; }
    HRESULT WINAPI GetDevice(Device**) override { return D3DERR_INVALIDCALL; }
    HRESULT WINAPI SetPrivateData(REFGUID, const void*, DWORD, DWORD) override { return D3DERR_INVALIDCALL; }
    HRESULT WINAPI GetPrivateData(REFGUID, void*, DWORD*) override { return D3DERR_NOTFOUND; }
    HRESULT WINAPI FreePrivateData(REFGUID) override { return D3DERR_NOTFOUND; }
    DWORD WINAPI SetPriority(DWORD) override { return 0; }
    DWORD WINAPI GetPriority() override { return 0; }
    void WINAPI PreLoad() override {}
};
static_assert(sizeof(Instances) <= 16);
Instances tag(0);
uintptr_t* __cdecl Allocate(uintptr_t* out, UINT bytes, void* data, int dynamic) {
    if (bytes && bytes <= UINT_MAX - 16 && !data && dynamic) {
        if (void* p = _aligned_malloc(bytes + 16, 16)) {
            *out = uintptr_t(new(p) Instances(bytes)) + 4;
            return out;
        }
    }
    // The stock managed path also survives Reset.
    return reinterpret_cast<decltype(&Allocate)>(0x403170)(out, bytes, data, 0);
}

// Separate slots keep simultaneous streams independent. Rebinding an
// unchanged source needs no copy. The address alone is insufficient as
// the heap can reuse it. Each new object starts with all slot bits clear.
struct Upload { VB* vb; UINT capacity; const Instances* last; };
Upload slots[16]{};
Device* owner;
uintptr_t watched;
using ResetFn = HRESULT (WINAPI*)(Device*, D3DPRESENT_PARAMETERS*);
ResetFn originalReset;

void Drop() {
    for (auto& s : slots) {
        if (s.vb) s.vb->Release();
        s = {};
    }
    owner = nullptr;
}
HRESULT WINAPI Reset(Device* d, D3DPRESENT_PARAMETERS* pp) {
    Drop();
    return originalReset(d, pp);
}
VB* Stream(Device* d, UINT slot, Instances* src) {
    if (slot >= 16) return nullptr;
    if (owner != d) {
        Drop();
        uintptr_t vt = *reinterpret_cast<uintptr_t*>(d);
        if (!watched && ub::HookSlot(vt, 16 * 4, ub::VT(d, 16 * 4), (void*)Reset, (void**)&originalReset, "particle reset"))
            watched = vt;
        if (watched != vt) return nullptr;
        owner = d;
    }
    auto& s = slots[slot];
    const UINT bit = 1u << slot;
    if ((src->uploaded & bit) && s.last == src) return s.vb;
    s.last = nullptr;
    if (src->size > s.capacity) {
        UINT capacity = src->size < 4096 ? 4096 : src->size;
        VB* v = nullptr;
        if (FAILED(d->CreateVertexBuffer(capacity, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &v, nullptr)))
            return nullptr;
        if (s.vb) s.vb->Release();
        s = {v, capacity, nullptr};
    }
    void* p = nullptr;
    if (FAILED(s.vb->Lock(0, src->size, &p, D3DLOCK_DISCARD))) return nullptr;
    memcpy(p, src->Data(), src->size);
    if (FAILED(s.vb->Unlock())) return nullptr;
    s.last = src;
    src->uploaded |= bit;
    return s.vb;
}
HRESULT WINAPI Bind(Device* d, UINT slot, VB* v, UINT offset, UINT stride) {
    v = Stream(d, slot, static_cast<Instances*>(v));
    if (!v) {
        static bool warned;
        if (!warned) ub::Log("ParticleReset: instance upload failed");
        warned = true;
    }
    return d->SetStreamSource(slot, v, offset, stride);
}
// The original caller already has the buffer in ECX and the device
// vtable in EDX. Keep ordinary vertex streams on that exact call path.
__declspec(naked) void Dispatch() {
    __asm {
        test ecx, ecx
        jz stock
        mov eax, [ecx]
        cmp eax, dword ptr [tag]
        jne stock
        jmp Bind
    stock:
        jmp dword ptr [edx+190h]
    }
}

// The pool keeps two buffers ready and remembers for how many particles (+14). Its InitDynamicRHI makes new ones for 32 after a reset
// but leaves the number alone. The next emitter with more than 32 then writes its matrices past the end (00D9E575 sees no need to grow).
// The driver's memory hides that, our heap does not: the game crashed 0.1 s after a change of resolution in the flight.
void __fastcall Refill(char* pool, void*, UINT count) {
    const UINT known = ub::At<UINT>(pool, 0x14);
    reinterpret_cast<void(__thiscall*)(void*, UINT)>(0xD9C200)(pool, known > count ? known : count);
}

void Ready() {
    // Native D3D9 also refuses Reset while the game's default-pool streams are live.
    // This includes the reset when switching vertical sync during play.
    // Preflight both producers and the consumer. Install the consumer first.
    if (memcmp((void*)0xD9C439, "\x6A\x20\x8B\xCE\xE8\xBE\xFD\xFF\xFF\x83\xC6\x38", 12) ||
        memcmp((void*)0xD9E575, "\x39\x79\x14\x73\x11", 5) ||
        memcmp((void*)0xD958EB, "\x6A\x01\x6A\x00\x56\x50\xE8\x7A\xD8\x66\xFF", 11) ||
        memcmp((void*)0xD9E66F, "\x6A\x01\x8D\x34\x7F\x6A\x00\xC1\xE6\x04\x8D\x4C\x24\x28\x56\x51\xE8\xEC\x4A\x66\xFF", 21) ||
        memcmp((void*)0x18BA1BC, "\x8D\x48\xFC\xEB\x02\x33\xC9\x8B\x7C\x24\x14\x8B\x46\x10"
                                 "\x8B\x10\x57\x8B\x7C\x24\x10\x6A\x00\x51\x57\x50", 26)) {
        ub::Log("SKIP ParticleReset: unexpected instance buffer path");
        return;
    }
    BYTE call[] = {0xE8,0,0,0,0,0x90,0x90,0x90};
    uintptr_t rel = uintptr_t(Dispatch) - 0x18BA1DB;
    memcpy(call + 1, &rel, 4);
    if (ub::PatchBytes(0x18BA1D6, call, "\x8B\x82\x90\x01\x00\x00\xFF\xD0", 8, "particle stream source") &&
        ub::PatchCall(0xD9C43D, 0xD9C200, (void*)Refill, "particle pool after a reset") &&
        ub::PatchCall(0xD958F1, 0x403170, (void*)Allocate, "particle pool storage") &&
        ub::PatchCall(0xD9E67F, 0x403170, (void*)Allocate, "particle fallback storage"))
        ub::Log("ParticleReset: discardable instance uploads");
}
}
UB_MODULE(particle_reset, "ParticleReset", nullptr, Ready, nullptr, nullptr);
