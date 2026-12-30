// Test builds only, linked by exact62/build.bat. UNBOUND_Harness_Frames=<file> saves one picture after every
// FramesEvery-th recorded step (default 1) and after the last: the back buffer at Present, scaled to 1280x720 on the
// GPU, written by a worker thread. File: "UBFRAME1", width, height, every, flags (1 = candidate), 8 reserved bytes,
// then per picture a 32-bit step number and width x height BGR pixels, top row first.
// Present runs on the render thread, which can still be busy with the previous engine tick. So the game thread names
// the step before its tick draws. Each tick draws one picture, and at its end the game thread waits until the render
// thread has shown as many pictures as there were ticks.
#include "core/core.h"
#include "core/paths.h"
#include "render/device_method.h"
#include "frames.h"
#include <d3d9.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace {
constexpr UINT W = 1280, H = 720, Slots = 12, Bytes = W * H * 4;
using Present_t = HRESULT(WINAPI*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using SwapPresent_t = HRESULT(WINAPI*)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);
using Reset_t = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using EndScene_t = HRESULT(WINAPI*)(IDirect3DDevice9*);
ub::DeviceMethod<Present_t, 17> devicePresent;
ub::DeviceMethod<SwapPresent_t, 3> swapPresent;
ub::DeviceMethod<Reset_t, 16> reset;
ub::DeviceMethod<EndScene_t, 42> endScene;
thread_local bool inside;

ub::paths::Path path;
int every = 1;
bool candidate, armed, closing, stopped, calibrated;  // game thread
unsigned issued, late, extra;
std::atomic<bool> taking, broken;
std::atomic<int> tag{-1};
std::atomic<unsigned> shown, missed, superseded;
HANDLE presented;
FILE* file;

// Pictures waiting for the worker: slots head .. head+count-1, in order.
SRWLOCK lock = SRWLOCK_INIT;
CONDITION_VARIABLE changed = CONDITION_VARIABLE_INIT;
uint8_t* pool;
int stepOf[Slots];
unsigned head, count;
bool done;

DWORD WINAPI Write(void*) {
    static uint8_t out[W * H * 3];
    unsigned saved = 0;
    bool ok = true;
    for (;;) {
        AcquireSRWLockExclusive(&lock);
        while (!count && !done) SleepConditionVariableSRW(&changed, &lock, INFINITE, 0);
        const unsigned n = count, i = head;
        const int step = stepOf[i];
        ReleaseSRWLockExclusive(&lock);
        if (!n) break;
        const uint8_t* p = pool + size_t(i) * Bytes;
        for (size_t k = 0; k < W * H; ++k) memcpy(out + 3 * k, p + 4 * k, 3);
        ok = ok && fwrite(&step, 4, 1, file) == 1 && fwrite(out, sizeof out, 1, file) == 1;
        saved += ok;
        AcquireSRWLockExclusive(&lock);
        head = (head + 1) % Slots;
        --count;
        ReleaseSRWLockExclusive(&lock);
        WakeAllConditionVariable(&changed);
    }
    const bool error = ferror(file) != 0;
    ok = !fclose(file) && !error && ok;
    if (!ok) ub::Log("ERROR exact62 frames: write failed");
    ub::Log("exact62 frames: done, %u pictures, %u missed, %u steps without own picture",
            saved, missed.load(), superseded.load());
    return 0;
}
// The reference waits for the disk. The candidate's clock runs on, so it drops the picture instead.
uint8_t* Claim(unsigned& index) {
    const ULONGLONG end = GetTickCount64() + (candidate ? 20 : 5000);
    AcquireSRWLockExclusive(&lock);
    while (count == Slots) {
        const ULONGLONG now = GetTickCount64();
        if (now >= end || !SleepConditionVariableSRW(&changed, &lock, DWORD(end - now), 0)) break;
    }
    const bool free = count < Slots;
    index = (head + count) % Slots;
    ReleaseSRWLockExclusive(&lock);
    return free ? pool + size_t(index) * Bytes : nullptr;
}
void Commit(unsigned index, int step) {
    AcquireSRWLockExclusive(&lock);
    stepOf[index] = step;
    ++count;
    ReleaseSRWLockExclusive(&lock);
    WakeAllConditionVariable(&changed);
}

// Render thread only.
IDirect3DDevice9* owner;
IDirect3DSurface9 *full, *scaled, *mem;
D3DFORMAT scaledFormat;
void Forget() {
    IDirect3DSurface9** all[] = {&full, &scaled, &mem};
    for (auto s : all)
        if (*s) { (*s)->Release(); *s = nullptr; }
}
const char* Copy(IDirect3DDevice9* d, IDirect3DSurface9* bb, int step) {
    D3DSURFACE_DESC b;
    if (FAILED(bb->GetDesc(&b))) return "back buffer";
    if (b.Format == D3DFMT_A16B16G16R16F) {
        broken = true;
        return "floating point back buffer, run with UNBOUND_Graphics_HDR=off";
    }
    const bool eight = b.Format == D3DFMT_A8R8G8B8 || b.Format == D3DFMT_X8R8G8B8;
    const D3DFORMAT format = eight ? b.Format : D3DFMT_A8R8G8B8;
    if (owner != d) {
        full = scaled = mem = nullptr;   // they belonged to the previous device
        owner = d;
    }
    if (scaled && scaledFormat != format) Forget();
    IDirect3DSurface9* source = bb;
    if (b.MultiSampleType != D3DMULTISAMPLE_NONE) {
        D3DSURFACE_DESC f{};
        if (full && (FAILED(full->GetDesc(&f)) || f.Width != b.Width || f.Height != b.Height || f.Format != b.Format)) {
            full->Release();
            full = nullptr;
        }
        if (!full && FAILED(d->CreateRenderTarget(b.Width, b.Height, b.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &full, nullptr)))
            return "resolve target";
        if (FAILED(d->StretchRect(bb, nullptr, full, nullptr, D3DTEXF_NONE))) return "resolve";
        source = full;
    }
    scaledFormat = format;
    if (!scaled && FAILED(d->CreateRenderTarget(W, H, format, D3DMULTISAMPLE_NONE, 0, FALSE, &scaled, nullptr)))
        return "scaled target";
    if (!mem && FAILED(d->CreateOffscreenPlainSurface(W, H, format, D3DPOOL_SYSTEMMEM, &mem, nullptr)))
        return "system memory surface";
    RECT fit{0, 0, LONG(W), LONG(H)};
    if (UINT64(b.Width) * H > UINT64(b.Height) * W) {
        const LONG h = LONG(UINT64(b.Height) * W / b.Width) & ~1;
        fit.top = (LONG(H) - h) / 2;
        fit.bottom = fit.top + h;
    } else if (UINT64(b.Width) * H < UINT64(b.Height) * W) {
        const LONG w = LONG(UINT64(b.Width) * H / b.Height) & ~1;
        fit.left = (LONG(W) - w) / 2;
        fit.right = fit.left + w;
    }
    if (fit.bottom - fit.top != LONG(H) || fit.right - fit.left != LONG(W)) d->ColorFill(scaled, nullptr, D3DCOLOR_XRGB(0, 0, 0));
    if (FAILED(d->StretchRect(source, nullptr, scaled, &fit, D3DTEXF_LINEAR)) &&
        FAILED(d->StretchRect(source, nullptr, scaled, &fit, D3DTEXF_NONE))) return "scale";
    D3DLOCKED_RECT r;
    if (FAILED(d->GetRenderTargetData(scaled, mem)) || FAILED(mem->LockRect(&r, nullptr, D3DLOCK_READONLY))) return "read back";
    unsigned index;
    if (uint8_t* to = Claim(index)) {
        for (UINT y = 0; y < H; ++y) memcpy(to + y * W * 4, (const uint8_t*)r.pBits + y * r.Pitch, W * 4);
        Commit(index, step);
    } else {
        ++missed;
    }
    mem->UnlockRect();
    return nullptr;
}
void Take(IDirect3DDevice9* d, IDirect3DSwapChain9* s) {
    if (!taking.load(std::memory_order_acquire)) return;
    const int step = tag.exchange(-1);
    IDirect3DSurface9* bb = nullptr;
    if (step >= 0 && !broken) {
        const char* error = FAILED(s ? s->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb)
                                     : d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) ? "back buffer" : Copy(d, bb, step);
        if (bb) bb->Release();
        if (error) {
            static unsigned logged;
            if (logged++ < 4 || broken) ub::Log("ERROR exact62 frames: %s at step %d", error, step);
            ++missed;
        }
    }
    shown.fetch_add(1);
    SetEvent(presented);
}
HRESULT WINAPI DevicePresent(IDirect3DDevice9* d, const RECT* a, const RECT* b, HWND w, const RGNDATA* g) {
    auto original = devicePresent.Previous(d);
    if (!original) return D3DERR_INVALIDCALL;
    if (inside) return original(d, a, b, w, g);
    inside = true;
    Take(d, nullptr);
    const HRESULT r = original(d, a, b, w, g);
    inside = false;
    return r;
}
HRESULT WINAPI SwapPresent(IDirect3DSwapChain9* s, const RECT* a, const RECT* b, HWND w, const RGNDATA* g, DWORD f) {
    auto original = swapPresent.Previous(s);
    if (!original) return D3DERR_INVALIDCALL;
    IDirect3DDevice9* d;
    if (inside || FAILED(s->GetDevice(&d))) return original(s, a, b, w, g, f);
    inside = true;
    Take(d, s);
    d->Release();
    const HRESULT r = original(s, a, b, w, g, f);
    inside = false;
    return r;
}
// The swap chain is only asked for on the render thread, which owns the device.
HRESULT WINAPI EndScene(IDirect3DDevice9* d) {
    auto original = endScene.Previous(d);
    if (!original) return D3DERR_INVALIDCALL;
    static bool chained;
    IDirect3DSwapChain9* s;
    if (!chained && SUCCEEDED(d->GetSwapChain(0, &s))) {
        chained = true;
        swapPresent.Install(s, SwapPresent, "frames swap chain present");
        s->Release();
    }
    return original(d);
}
HRESULT WINAPI Reset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* p) {
    auto original = reset.Previous(d);
    if (!original) return D3DERR_INVALIDCALL;
    if (d == owner) Forget();
    return original(d, p);
}

void Stop() {
    armed = false;
    stopped = true;
    taking = false;
    if (tag.exchange(-1) >= 0) ++missed;
    AcquireSRWLockExclusive(&lock);
    done = true;
    ReleaseSRWLockExclusive(&lock);
    WakeAllConditionVariable(&changed);
}
}

void frames::Post() {
    if (!armed) return;
    if (!calibrated) {
        // Pictures drawn before arming: wait until the render thread has shown all of them.
        for (unsigned seen = shown.load();; seen = shown.load()) {
            WaitForSingleObject(presented, 100);
            if (shown.load() == seen) break;
        }
        issued = shown.load();
        calibrated = true;
        return;
    }
    // Every engine tick draws one picture. Once it is shown the render thread is idle, so the
    // next Present belongs to the next tick and the step it names.
    ++issued;
    // The reference's clock does not run on while it waits, the candidate's does.
    for (const ULONGLONG end = GetTickCount64() + (candidate ? 250 : 2000); shown.load() < issued && GetTickCount64() < end;)
        WaitForSingleObject(presented, 10);
    const unsigned now = shown.load();
    if (now < issued) {
        issued = now;
        const int step = tag.exchange(-1);
        if (step >= 0) ++missed;
        ub::Log("exact62 frames: no picture in time for step %d", step);
        if (++late == 3) {
            ub::Log("ERROR exact62 frames: no picture in three engine ticks");
            Stop();
        }
        return;
    }
    issued = now;
    late = 0;
    // The last step's picture can arrive one tick later.
    if (closing && (tag.load() < 0 || ++extra > 3)) Stop();
}

void frames::Arm(bool isCandidate) {
    if (armed || stopped) return;
    stopped = true;   // one attempt
    ub::paths::Diagnostic(path, "Frames");
    every = ub::CfgInt("Harness", "FramesEvery", 1);
    candidate = isCandidate;
    if (!path[0]) return;
    if (every < 1 || every > 62) return ub::Log("ERROR exact62 frames: FramesEvery must be 1 to 62");
    auto d = ub::Global<IDirect3DDevice9*>(0x2079CCC);
    pool = (uint8_t*)VirtualAlloc(nullptr, size_t(Slots) * Bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    presented = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!d || !pool || !presented || _wfopen_s(&file, path, L"wb") || !file) {
        ub::Log("ERROR exact62 frames: cannot start (device %p, memory %p, file %d)", (void*)d, (void*)pool, file != nullptr);
        return;
    }
    setvbuf(file, nullptr, _IOFBF, 1 << 20);
    struct { char magic[8]; unsigned width, height, every, flags, reserved[2]; } header{
        {'U','B','F','R','A','M','E','1'}, W, H, unsigned(every), unsigned(candidate), {}};
    static_assert(sizeof header == 32);
    HANDLE worker = nullptr;
    if (fwrite(&header, sizeof header, 1, file) != 1 || !devicePresent.Install(d, DevicePresent, "frames device present") ||
        !endScene.Install(d, EndScene, "frames end scene") || !reset.Install(d, Reset, "frames reset") ||
        !(worker = CreateThread(nullptr, 0, Write, nullptr, 0, nullptr))) {
        ub::Log("ERROR exact62 frames: cannot install");
        fclose(file);
        return;
    }
    CloseHandle(worker);
    stopped = false;
    armed = true;
    taking.store(true, std::memory_order_release);
    ub::Log("exact62 frames: every %d steps, %s, to %s", every, candidate ? "candidate" : "reference", ub::paths::Utf8(path).text);
}

void frames::Stepped(int step, bool last) {
    if (!armed) return;
    if ((step % every == 0 || last) && tag.exchange(step) >= 0) ++superseded;
    closing |= last;
}
