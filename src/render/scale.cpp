// Scale the renderer's copy only. Canvas, the camera and ScreenPercentage stay native.
#include "../core/script.h"
#include "supersampling.h"
#include "scene_targets.h"
#include "smoothing.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <d3d9.h>
#include <numeric>

namespace {
using ub::At;
using ub::Global;

struct Rect {
    int x, y, w, h;
    bool operator==(const Rect&) const = default;
};

// One unit is the smallest integer rectangle with this aspect ratio. Aim for
// steps near 2.5%, aligned for quarter-sized filters where the mode allows.
struct Ladder {
    Rect output;
    int units, stride, floor, maximum;
    Rect Scene(int n) const {
        const int w = (output.w * n + units / 2) / units, h = (output.h * n + units / 2) / units;
        if (n > units) return {0, 0, w, h};
        return {output.x + (output.w - w) / 2, output.y + (output.h - h) / 2, w, h};
    }
    int Fixed(float percent) const {
        return std::clamp(int(std::round(units * double(percent) / 100)), floor, maximum);
    }
};

Ladder Sizes(Rect r, float minimum, int top = 100) {
    int n = std::gcd(r.w, r.h);
    // A mode such as 1366x768 has only two exact steps. Round to the
    // nearest pixel on each axis for the new quarter steps in these modes.
    if (top > 100 && n % 4) n = 100;
    int align = n >= 80 && !(n % 4) ? 4 : 1;
    int stride = align * std::max(1, (n + 20 * align) / (40 * align));
    int floor = std::max({int(std::ceil(n * double(minimum) / 100)), (100 * n + r.w - 1) / r.w, (100 * n + r.h - 1) / r.h});
    if (minimum > 0) floor = n - (n - floor) / stride * stride;
    return {r, n, stride, std::min(n, floor), n * top / 100};
}

struct Picture {
    Ladder sizes;
    int size;
    unsigned generation;
    bool Reduced() const { return size < sizes.units; }
    bool Scaled() const { return size != sizes.units; }
};

using ViewCopy = void*(__thiscall*)(void*, void*);
using SubmitFn = void(__cdecl*)(void*, void*);
using InitFn = void(__thiscall*)(void*);
using FinishFn = void(__thiscall*)(void*, void*);
using UpscaleFn = int(__thiscall*)(void*);
using InverseFn = void(__thiscall*)(void*, int*, int*, int*, int*, float, float, float, float);
UpscaleFn originalUpscale;
float fixedPercent, minimumPercent, fps;
void* playerClass;

// The game thread publishes before the engine can enqueue this view. Each
// slot lives until the render thread takes its own copy, even in serial mode.
struct Slot {
    std::atomic<void*> view{};
    Picture picture;
} slots[8];
struct Submission { void* source; Picture picture; void* copy; };
thread_local Submission submitting;
thread_local Picture drawing;
thread_local void* activeView;

void SetRectangle(void* view, Rect r) {
    At<float>(view, 0x24) = float(r.x);
    At<float>(view, 0x28) = float(r.y);
    At<float>(view, 0x2C) = float(r.w);
    At<float>(view, 0x30) = float(r.h);
}

void Publish(void* view, Picture picture) {
    for (auto& slot : slots) if (!slot.view.load(std::memory_order_acquire)) {
        slot.picture = picture;
        if (picture.Reduced()) SetRectangle(view, picture.sizes.Scene(picture.size));
        slot.view.store(view, std::memory_order_release);
        submitting.copy = view;
        return;
    }
    // No room for the destination. Leave this picture completely alone.
}

void* __fastcall Copy(void* dest, void*, void* source) {
    void* view = ((ViewCopy)0xCE2270)(dest, source);
    if (source && source == submitting.source && view == dest) {
        submitting.source = nullptr;
        Publish(view, submitting.picture);
    }
    return view;
}

bool Playing(void* scene) {
    void* world = Global<void*>(0x1FFBCA4);
    void* engine = Global<void*>(0x1FF8B20);
    if (!world || !engine || !scene || At<void*>(world, 0x40) != scene || At<int>(engine, 0x2C0) != 1 ||
        Global<int>(0x1FFB250) || Global<int>(0x1FFBCA8) || (At<unsigned>(engine, 0x454) & 1)) return false;
    auto players = At<void**>(engine, 0x2BC);
    auto pc = players && *players ? At<void*>(*players, 0x40) : nullptr;
    // A scripted camera (including the flight) can still be a full 3D view.
    if (!pc || (At<unsigned>(pc, 0x2EC) & 0x80000) ||
        (!supersampling::enabled && (At<unsigned char>(pc, 0x2FD) || (At<unsigned>(pc, 0x2EC) & 0x4000))) ||
        !ub::IsA(At<void*>(pc, 0x1C0), playerClass)) return false;
    // WorldInfo at actor zero. Exclude startup, blocking/high priority loads and pause.
    void* level = At<void*>(world, 0x50);
    auto actors = level && At<int>(level, 0x40) > 0 ? At<void**>(level, 0x3C) : nullptr;
    void* info = actors ? *actors : nullptr;
    if (!info || (At<unsigned>(info, 0x1D0) & 0x182300) != 0x200 ||
        At<void*>(info, 0xC54) || !(At<float>(info, 0xC34) >= 1)) return false;
    // As in LevelReady, a ticking world can still be waiting for visible parts.
    auto parts = At<void**>(info, 0xBEC);
    int count = At<int>(info, 0xBF0);
    if (count < 0 || count > At<int>(info, 0xBF4) || (count && !parts)) return false;
    for (int i = 0; i < count; ++i) if (parts[i]) {
        unsigned flags = At<unsigned>(parts[i], 0x60);
        if ((flags & 0x180) && !At<void*>(parts[i], 0x44)) return false;
        if ((flags & 0x101) == 0x100) return false;
    }
    return true;
}

void* MainView(void* canvas, void* family, Rect& out) {
    if (!playerClass || !canvas || At<void*>(canvas, 0x10) || !family || At<int>(family, 4) != 1 ||
        At<int>(family, 0x38) != 1 || !(At<float>(family, 0x20) > 0) ||
        (At<unsigned>(family, 0x14) & 0x801000) != 0x1000 || (At<unsigned>(family, 0x18) & 0x80000) ||
        Global<int>(0x1FFA8C8) || Global<float>(0x1FFA890) != 100 || Global<int>(0x1FFB220) ||
        !Playing(At<void*>(family, 0x10))) return nullptr;
    auto views = At<void**>(family, 0);
    void* v = views ? *views : nullptr;
    void* target = At<void*>(family, 0xC);
    if (!target || !v || !At<void*>(v, 4) || At<float>(v, 0xCC) != 0 ||
        !(At<float>(v, 0x90) > 0 && At<float>(v, 0xA4) > 0)) return nullptr;
    using Extent = int(__thiscall*)(void*);
    int w = ((Extent)ub::VT(target, 8))(target), h = ((Extent)ub::VT(target, 12))(target);
    if (w < 100 || h < 100 || w > 16384 || h > 16384) return nullptr;
    // Keep the original bars unless FillScreen already removed them.
    const float x = At<float>(v, 0x24), y = At<float>(v, 0x28), vw = At<float>(v, 0x2C), vh = At<float>(v, 0x30);
    if (x != 0 || y != 0 || vw != w || vh != h) {
        if (!supersampling::enabled || !(x >= 0 && y >= 0 && vw >= 100 && vh >= 100 && x + vw <= w && y + vh <= h) ||
            (vw != w && vh != h) || std::abs(2*x + vw - w) > 1 || std::abs(2*y + vh - h) > 1) return nullptr;
    }
    out = {int(x), int(y), int(vw), int(vh)};
    return v;
}

std::atomic<unsigned> resetCount;
std::atomic<uint64_t> requested; // generation and desired size, never a pointer into the other thread
void __cdecl Submit(void* canvas, void* family) {
    static void* scene;
    static Rect last;
    static unsigned generation, resets;
    static int lastTop;
    Submission saved = submitting;
    Rect out{};
    void* view = MainView(canvas, family, out);
    void* current = view ? At<void*>(family, 0x10) : nullptr;
    unsigned reset = resetCount.load();
    int top = supersampling::percent.load();
    if (scene != current || last != out || reset != resets || top != lastTop) {
        ++generation;
        scene = current;
        last = out;
        resets = reset;
        lastTop = top;
    }
    submitting = {};
    if (view) {
        Ladder sizes = Sizes(out, fps ? minimumPercent : 0, top);
        int size = top > 100 ? sizes.maximum : sizes.Fixed(fixedPercent);
        uint64_t choice = requested.load();
        if (fps && (choice >> 32) == generation) size = std::clamp(int(choice), sizes.floor, sizes.maximum);
        submitting = {view, {sizes, size, generation}};
    }
    ((SubmitFn)0xCE8160)(canvas, family);
    submitting = saved;
}

void Record(const Picture& p);

// CE7AB0 clamps the integer viewport to the backbuffer. The planar probe
// reads it *before* InitViews (F9BF7B..F9C05D) to work out how much of
// the mirror to fill. Give it the same fraction of the buffer as the
// material will sample. Only touch our copy, before the render command
// is submitted. Keep the destination and the allocation request native.
void* __fastcall ConstructMain(void* renderer, void*, void* family, void* proxy, void* matrix, int a, int b) {
    using Constructor = void*(__thiscall*)(void*, void*, void*, void*, int, int);
    auto result = ((Constructor)0xCE7AB0)(renderer, family, proxy, matrix, a, b);
    const Picture& p = submitting.picture;
    auto view = submitting.copy;
    if (result == renderer && view && view == At<void*>(renderer, 0x44) &&
        p.size > p.sizes.units && At<int>(renderer, 0x48) == 1 && !At<int>(renderer, 0x100))
        At<Rect>(view, 0x34) = p.sizes.Scene(p.size);
    return result;
}

// Finish the main view before culling, using the current buffer extents
// (a reset can overtake a queued view). Match CE7E55's UV scale and bias.
void Enlarge(void* renderer, void* view, Picture& p) {
    Rect s = p.sizes.Scene(p.size);
    int w = Global<int>(0x1FFCC1C), h = Global<int>(0x1FFCC20);
    if (s.w > w || s.h > h || supersampling::percent.load() == 100 ||
        At<int>(renderer, 0x100) || At<int>(renderer, 0x48) != 1) {
        // The scene target is local to this view. The viewport at +0x24
        // already contains any black bars. Offsetting both shifts it twice.
        At<Rect>(view, 0x34) = {0, 0, p.sizes.output.w, p.sizes.output.h};
        p.size = p.sizes.units;
        return;
    }
    SetRectangle(view, s);
    At<int>(view, 0x34) = At<int>(view, 0x38) = 0;
    At<int>(renderer, 0xA0) = At<int>(view, 0x3C) = s.w;
    At<int>(renderer, 0xA4) = At<int>(view, 0x40) = s.h;
    float offset = Global<float>(0x1F67608);
    At<float>(view, 0x230) = .5f * s.w / w;
    At<float>(view, 0x234) = -.5f * s.h / h;
    At<float>(view, 0x238) = (.5f * s.h + offset) / h;
    At<float>(view, 0x23C) = (.5f * s.w + offset) / w;
}

// Inside the main render call, after its captures. CE8122 belongs to the
// requery clock and the timing harness can still wrap CE6C80 itself.
void __fastcall InitViews(void* renderer, void*) {
    void* view = At<void*>(renderer, 0x44);
    if (view) for (auto& slot : slots) if (slot.view.load(std::memory_order_acquire) == view) {
        drawing = slot.picture;
        slot.view.store(nullptr, std::memory_order_release);
        activeView = view;
        if (drawing.size > drawing.sizes.units) Enlarge(renderer, view, drawing);
        Record(drawing);
        break;
    }
    ((InitFn)0xCE32F0)(renderer);
}

int __fastcall Upscale(void* settings, void*) {
    return activeView && drawing.Scaled() ? 1 : originalUpscale(settings);
}
void __fastcall Destination(void* settings, void*, int* x, int* y, int* w, int* h, float vx, float vy, float vw, float vh) {
    if (!activeView || !drawing.Scaled())
        return ((InverseFn)0xB31D70)(settings, x, y, w, h, vx, vy, vw, vh);
    Rect r = drawing.sizes.output;
    *x = r.x; *y = r.y; *w = r.w; *h = r.h;
}
void __fastcall Finish(void* renderer, void*, void* view) {
    supersampling::resolving = view == activeView && drawing.size > drawing.sizes.units && At<int>(view, 0x24C);
    ((FinishFn)0x10660F0)(renderer, view);
    supersampling::resolving = false;
    if (view == activeView) {
        // The very next call runs SMAA at output size, before Canvas.
        if (drawing.Scaled()) SetRectangle(view, drawing.sizes.output);
        activeView = nullptr;
    }
}

// The first reading after a change belongs entirely to the new size.
// Give up detail quickly. Restore it only if even scaling the entire cost
// by the next pixel ratio would still leave headroom.
struct Controller {
    int size;
    double filtered, over, spare;

    bool Measure(const Ladder& l, int measured, double ms, double elapsed, double target) {
        if (size != measured || !(ms > 0 && std::isfinite(ms)) || !(target > 0)) return false;
        double budget = 0.94 * 1000 / target;
        double dt = std::clamp(elapsed, 0.0, 0.05);
        if (!filtered) filtered = ms;
        else filtered += (ms - filtered) * (1 - std::exp(-dt / (ms > filtered ? .025 : .12)));
        int up = std::min(size + l.stride, l.maximum);
        double ratio = double(up) / size;
        over = filtered > budget ? over + dt : 0;
        spare = filtered * ratio * ratio < .97 * budget ? spare + dt : 0;
        int next = size;
        if (over >= .018 || filtered > 1.15 * budget) {
            int steps = filtered > 1.15 * budget && l.stride * 40 <= l.units ? 2 : 1;
            next = std::max(l.floor, size - steps * l.stride);
        } else if (spare >= .22) next = up;
        if (next == size) return false;
        *this = {next};
        return true;
    }
};

struct Stats {
    double since, sum, gpu;
    unsigned frames, reduced, samples;
    int minimum;
} stats;

struct Sample {
    IDirect3DQuery9 *start, *stop, *freq, *disjoint;
    Picture picture;
    double time;
    unsigned revision;
    bool valid;

    HRESULT Poll(double& ms) {
        UINT64 a{}, b{}, hz{};
        BOOL lost{};
        HRESULT hr = stop->GetData(&b, sizeof b, 0);
        if (hr == S_OK) hr = start->GetData(&a, sizeof a, 0);
        if (hr == S_OK) hr = freq->GetData(&hz, sizeof hz, 0);
        if (hr == S_OK) hr = disjoint->GetData(&lost, sizeof lost, 0);
        if (hr != S_OK) return hr;
        if (valid && !lost && hz && b > a) ms = double(b - a) * 1000 / double(hz);
        return S_OK;
    }
};

constexpr int capacity = 8;
struct Timer {
    IDirect3DDevice9* device;
    Sample ring[capacity];
    int first, pending;
    Sample* open;
    unsigned generation, revision;
    Controller control;
    double last;
    bool failed;

    void Release() {
        for (auto& s : ring)
            for (auto q : {s.start, s.stop, s.freq, s.disjoint}) if (q) q->Release();
        *this = {};
        requested.store(0);
        ++resetCount;
    }

    void Fail(IDirect3DDevice9* d) {
        Release();
        device = d;
        failed = true;
        ub::Log("SceneScale: no GPU timestamps, automatic sizing stays native");
    }

    void Poll(double now) {
        while (pending) {
            Sample& s = ring[first];
            double ms = 0;
            HRESULT hr = s.Poll(ms);
            if (hr == S_FALSE) break;               // never retry a pending result this picture
            if (hr != S_OK) return Fail(device);
            first = (first + 1) % capacity;
            --pending;
            const Picture& p = s.picture;
            if (!ms || !p.size || p.generation != generation || now - s.time > .25) continue;
            stats.gpu += ms;
            ++stats.samples;
            if (!fps || revision != s.revision || control.size != p.size) continue;
            double elapsed = last ? s.time - last : 0;
            last = s.time;
            if (control.Measure(p.sizes, p.size, ms, elapsed, fps)) {
                ++revision;
                requested.store((uint64_t(generation) << 32) | unsigned(control.size));
            }
        }
    }

    void Begin(IDirect3DDevice9* d) {
        if (device && (device != d || open)) Release();
        if (failed) return;
        if (!device) {
            device = d;
            for (auto& s : ring) {
                if (FAILED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &s.start)) ||
                    FAILED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &s.stop)) ||
                    FAILED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &s.freq)) ||
                    FAILED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &s.disjoint))) return Fail(d);
            }
        }
        double now = ub::Now();
        Poll(now);
        if (failed || pending == capacity) return;   // keep drawing with no new measurement
        open = &ring[(first + pending) % capacity];
        open->picture = {};
        open->time = now;
        open->valid = true;
        if (FAILED(open->disjoint->Issue(D3DISSUE_BEGIN)) || FAILED(open->start->Issue(D3DISSUE_END))) Fail(d);
    }

    void End(IDirect3DDevice9* d) {
        if (!open) return;
        if (device != d || FAILED(open->stop->Issue(D3DISSUE_END)) || FAILED(open->freq->Issue(D3DISSUE_END)) ||
            FAILED(open->disjoint->Issue(D3DISSUE_END))) return Fail(d);
        ++pending;
        open = nullptr;
    }
} timer;

void Record(const Picture& p) {
    double now = ub::Now();
    if (timer.generation != p.generation) {
        timer.generation = p.generation;
        timer.control = {p.sizes.maximum};
        timer.last = 0;
        stats = {};
    } else if (fps && timer.last && now - timer.last > .25) {
        // Measurements stopped. Don't hold a reduced size across a long gap.
        timer.control = {p.sizes.maximum};
        timer.last = 0;
        ++timer.revision;
        requested.store(0);
    }
    if (timer.open) {
        if (timer.open->picture.size) timer.open->valid = false;     // two main scenes in one viewport
        timer.open->picture = p;
        timer.open->revision = timer.revision;
    }

    Rect scene = p.sizes.Scene(p.size);
    if (!stats.since) {
        stats.since = now;
        ub::Log("SceneScale: gameplay %dx%d -> %dx%d", scene.w, scene.h, p.sizes.output.w, p.sizes.output.h);
    }
    if (!stats.frames || scene.w < stats.minimum) stats.minimum = scene.w;
    ++stats.frames;
    stats.sum += scene.w;
    stats.reduced += p.Reduced();
    if (now - stats.since >= 10) {
        double percent = 100.0 / p.sizes.output.w;
        ub::Log("SceneScale: %u pictures min %.1f%% mean %.1f%% current %dx%d (%.1f%%) below native %.1f%% GPU %.3f ms (%u samples)",
            stats.frames, stats.minimum * percent, stats.sum * percent / stats.frames, scene.w, scene.h, scene.w * percent,
            100.0 * stats.reduced / stats.frames, stats.samples ? stats.gpu / stats.samples : 0, stats.samples);
        stats = {now};
    }
}

// Replace only the game's calls to these three D3D methods. The harness
// still sees both viewport boundaries. Reset runs with rendering suspended.
bool installed;
HRESULT WINAPI BeginScene(IDirect3DDevice9* d) {
    HRESULT hr = d->BeginScene();
    if (installed && SUCCEEDED(hr)) timer.Begin(d);
    return hr;
}
HRESULT WINAPI EndScene(IDirect3DDevice9* d) {
    if (installed) timer.End(d);
    return d->EndScene();
}
HRESULT WINAPI Reset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* pp) {
    if (installed) timer.Release();
    return d->Reset(pp);
}

constexpr char predicate[] = "\x83\xB9\x7C\x01\x00\x00\x00";
constexpr char beginCall[] = "\x8B\x91\xA4\x00\x00\x00\x50\xFF\xD2";
constexpr char endCall[] = "\x8B\x91\xA8\x00\x00\x00\x50\xFF\xD2";
constexpr char resetCall[] = "\x8B\x41\x40\xFF\xD0";

template<size_t N> bool Match(uintptr_t at, const char (&bytes)[N]) {
    if (!memcmp((void*)at, bytes, N - 1)) return true;
    ub::Log("SKIP SceneScale: unexpected bytes at %08X", unsigned(at));
    return false;
}
bool Compatible() {
    // Check the whole route before the first write, including the non-null
    // scene branch, its two zero constructor arguments and the resolve draw.
    return Match(0xB43087, "\xE8\xD4\x50\x1A\x00") &&
           Match(0xCE8195, "\x83\x7B\x10\x00\x0F\x84\x01\x01\x00\x00") &&
           Match(0xCE8211, "\x6A\x00\xC1\xE1\x04\x6A\x00\x8D\x54\x11\xB0\x52\x56\x53\x8B\xC8\xE8\x8A\xF8\xFF\xFF") &&
           Match(0xCE7C1E, "\xE8\x4D\xA6\xFF\xFF") &&
           Match(0xCE6CDC, "\xE8\x0F\xC6\xFF\xFF") &&
           Match(0xCE762A, "\xE8\xC1\xEA\x37\x00") &&
           Match(0xB318E0, predicate) &&
           Match(0x10663CA, "\xE8\xA1\xB9\xAC\xFF") &&
           Match(0x10666B9, "\xE8\x72\xF4\x05\x00") &&
           Match(0x18B9B8C, beginCall) && Match(0x18B9D4D, endCall) && Match(0x18AF21E, resetCall);
}

void Call(uint8_t* code, uintptr_t at, uintptr_t fn) {
    code[0] = 0xE8;
    uintptr_t rel = fn - (at + 5);
    memcpy(code + 1, &rel, 4);
}
bool Early() {
    if (ub::fsrActive) return true;
    fixedPercent = ub::CfgFloat("Graphics", "SceneScale", 100);
    if (!(fixedPercent > 0 && fixedPercent < 100)) fixedPercent = 100;
    fps = ub::CfgFloat("Graphics", "KeepFps", 0);
    if (!(fps > 0 && std::isfinite(fps)) || fixedPercent < 100) fps = 0;
    bool larger = supersampling::install && fixedPercent == 100;
    if (!fps && fixedPercent == 100 && !larger) return true;
    minimumPercent = ub::CfgFloat("Graphics", "SmallestScene", 67);
    if (!(minimumPercent > 0 && minimumPercent <= 100)) minimumPercent = 67;
    if (!Compatible()) return false;
    if (larger && !supersampling::install()) return false;

    uint8_t begin[9] = {0x50, 0, 0, 0, 0, 0, 0x90, 0x90, 0x90}, end[9], reset[5];
    memcpy(end, begin, sizeof end);
    Call(begin + 1, 0x18B9B8D, uintptr_t(BeginScene));
    Call(end + 1, 0x18B9D4E, uintptr_t(EndScene));
    Call(reset, 0x18AF21E, uintptr_t(Reset));
    // Submit last. Without it the other hooks simply call through.
    installed = ub::HookFn(0xB318E0, (void*)Upscale, (void**)&originalUpscale, predicate, 7, "SceneScale upscale") &&
        ((larger && !fps) || (ub::PatchBytes(0x18B9B8C, begin, beginCall, 9, "SceneScale begin") &&
        ub::PatchBytes(0x18B9D4D, end, endCall, 9, "SceneScale end") &&
        ub::PatchBytes(0x18AF21E, reset, resetCall, 5, "SceneScale reset"))) &&
        ub::PatchCall(0x10663CA, 0xB31D70, (void*)Destination, "SceneScale destination") &&
        ub::PatchCall(0xCE762A, 0x10660F0, (void*)Finish, "SceneScale finish") &&
        supersampling::InstallViews((void*)InitViews) &&
        ub::PatchCall(0xCE7C1E, 0xCE2270, (void*)Copy, "SceneScale view copy") &&
        (!larger || ub::PatchCall(0xCE8221, 0xCE7AB0, (void*)ConstructMain, "Supersampling capture extent")) &&
        ub::PatchCall(0xB43087, 0xCE8160, (void*)Submit, "SceneScale submission");
    supersampling::enabled = installed && larger;
    if (installed) ub::Log("SceneScale: fixed %g%% KeepFps=%g SmallestScene=%g%%", fixedPercent, fps, minimumPercent);
    return installed;
}
void Ready() {
    if (installed) {
        playerClass = ub::FindObject("Class", "TdGame.TdPlayerPawn");
        if (!playerClass) ub::Log("SKIP SceneScale: no player pawn class");
    }
}
} // namespace
UB_MODULE(sceneScale, "SceneScale", Early, Ready, nullptr, nullptr);
