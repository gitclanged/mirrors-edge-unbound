// Render-thread work in 1.0.1.0. See docs/dev/LESS_WORK_RENDER.md for the decisions left to the engine.
#include "../core/core.h"
#include <atomic>
#include <chrono>
#include <cstring>
#include <intrin.h>
#include <new>

namespace {
using RenderFn = void(__fastcall*)(void*, void*);

// One writer on the render thread. The game thread samples the totals only for logging.
struct Counter {
    std::atomic<unsigned> value{};
    unsigned Get() const { return value.load(std::memory_order_relaxed); }
    void Add(unsigned n = 1) { value.store(Get() + n, std::memory_order_relaxed); }
};

// 13. Only the random check on an already visible, confirmed primitive. The other
// paths include the first query, hidden objects and a mandatory retry after a skipped query.
struct FrameClock {
    double last;
    uintptr_t scene, state;
    float world, real;
    bool paused;

    float Start(double now, uintptr_t nextScene, uintptr_t nextState, float gameTime, float realTime, bool pause) {
        const double dt = now - last;
        const bool same = last > 0 && nextScene && nextScene == scene && nextState && nextState == state
                       && gameTime >= world && realTime >= real && pause == paused;
        *this = {now, nextScene, nextState, gameTime, realTime, pause};
        return same && dt > 0 && dt < ub::kStockDt ? float(dt / ub::kStockDt) : 1.0f;
    }
} g_clock;

Counter g_frames, g_scaled;
void* g_scaledView;
float g_scale;
unsigned g_rolls;

// CE8122 is the main scene, unlike the capture calls to CE6C80. Sample even on
// frames with no eligible primitives. Float timestamps can repeat after hours in one level.
void __fastcall Render(void* renderer, void* edx) {
    ub::slow::Scope step(ub::Shared().watch.render, "scene draw");
    using Clock = std::chrono::steady_clock;
    const double now = std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
    void* view = ub::At<int>(renderer, 0x48) == 1 ? ub::At<void*>(renderer, 0x44) : nullptr;
    const float scale = g_clock.Start(now, ub::At<uintptr_t>(renderer, 0), view ? ub::At<uintptr_t>(view, 4) : 0,
        ub::At<float>(renderer, 0x20), ub::At<float>(renderer, 0x28), ub::At<float>(renderer, 0x24) == 0);
    g_scaledView = scale < 1 ? view : nullptr;
    g_scale = scale;
    g_rolls = 0;
    ((RenderFn)0xCE6C80)(renderer, edx);
    g_scaledView = nullptr;
    g_scaled.Add(g_rolls);
    g_frames.Add();
}

// Replace just FLD at 103B850. EBX = view, EDX = engine, ST(0) = original random draw.
// FCOMPI and FSTP in the game consume both values. No change to the stream or engine settings.
__declspec(naked) void Threshold() {
    __asm {
        fld dword ptr [edx + 364h]
        cmp ebx, g_scaledView
        jne done
        fmul dword ptr [g_scale]
        inc g_rolls
    done:
        ret
    }
}

// 3. The live factory owns the previous layout. Each component consists of a
// buffer pointer, offset/stride/type, one padding byte and the instancing flag.
struct Layout {
    uint32_t format, frequency, vertices, instances;
    struct Stream { uint32_t buffer, format, instanced; } streams[8];
};
static_assert(sizeof(Layout) == 0x70);
bool SameLayout(const Layout& a, const Layout& b) {
    if (((a.format ^ b.format) & 0xFFFFFF) || a.frequency != b.frequency || a.vertices != b.vertices) return false;
    for (int i = 0; i < 8; ++i) {
        const auto& x = a.streams[i];
        const auto& y = b.streams[i];
        if (x.buffer != y.buffer || ((x.format ^ y.format) & 0xFFFFFF) || x.instanced != y.instanced) return false;
    }
    return true;
}

Counter g_reused, g_stock;
void SetLayout(void* factory, const Layout& data, bool ready, RenderFn update) {
    Layout& old = ub::At<Layout>(factory, 0x1C0);
    // ReleaseRHI clears the handles even when the resource is still registered.
    // This factory has four declarations, no position-only declaration and three streams.
    const bool reuse = ready && (ub::At<uint8_t>(factory, 0x10) & 1) && ub::At<int>(factory, 0xD4) == 3
        && !ub::At<int>(factory, 0x198) && ub::At<void*>(factory, 0x19C) && !ub::At<void*>(factory, 0x1A0)
        && ub::At<void*>(factory, 0x1A4) && ub::At<void*>(factory, 0x1A8) && ub::At<void*>(factory, 0x1AC)
        && SameLayout(old, data);
    memcpy(&old, &data, sizeof data);
    if (reuse) {
        // B34990 copies all four words, including NumInstances at +1BC read by B34240.
        memcpy(&ub::At<uint32_t>(factory, 0x1B0), &data, 16);
        g_reused.Add();
    } else {
        update(factory, nullptr);
        g_stock.Add();
    }
}
void __fastcall Mesh(void* factory, const Layout* data) {
    void* rhi = ub::Global<void*>(0x1FF8AF0);
    const bool ready = ub::At<uintptr_t>(factory, 0) == 0x1C67DAC && ub::Global<int>(0x1FFD9D0)
                    && rhi && ub::VT(rhi, 0x18) == 0x18B6A80;
    SetLayout(factory, *data, ready, (RenderFn)0xB802B0);
}

// 7. The very first GetActorVisibility must still return the right answer for
// the most recently published view. Keep the owner pointers in traversal order.
// The stock lock, pointer swap, lookup and virtual deletion own this snapshot.
std::atomic<bool> g_requested{};
struct Owners final {
    void** items;
    int count = 0;
    explicit Owners(int capacity) : items(new (std::nothrow) void*[capacity]) {}
    virtual ~Owners() { delete[] items; }
    virtual int Contains(void* actor) const {
        g_requested.store(true, std::memory_order_release);
        for (int i = 0; i < count; ++i) if (items[i] == actor) return 1;
        return 0;
    }
};
using LookupFn = int(__fastcall*)(void*, void*, void*);
using PublishFn = void(__fastcall*)(void*, void*, Owners*);
using HiddenFn = int(__fastcall*)(void*, void*, void*, float);
LookupFn oLookup;
RenderFn oFinish;
Counter g_walks, g_fallback;

int __fastcall Lookup(void* history, void* edx, void* actor) {
    g_requested.store(true, std::memory_order_release); // even a read before the first picture selects stock
    return oLookup(history, edx, actor);
}

struct Bits {
    const unsigned* heap;
    int count, capacity;
    unsigned local[4];
    const unsigned* Words() const { return heap ? heap : local; }
};

bool FinishView(void* renderer, HiddenFn hidden, PublishFn publish) {
    if (g_requested.load() || ub::At<int>(renderer, 0x48) != 1) return false;
    void* view = ub::At<void*>(renderer, 0x44);
    void* state = ub::At<void*>(view, 4);
    if (state && ub::At<int>(state, 8) > 0) return false; // additional relevant-component set
    void* scene = ub::At<void*>(renderer, 0);
    const auto& live = ub::At<Bits>(scene, 0xE30);
    const auto& visible = ub::At<Bits>(view, 0x26C);
    if (live.count < 0 || live.count > visible.count) return false;
    void* history = ub::At<void*>(view, 0x10);
    Owners* owners = nullptr;
    if (history) {
        owners = new (std::nothrow) Owners(live.count);
        if (!owners || !owners->items) { delete owners; return false; }
    }

    const float time = ub::At<float>(renderer, 0x20);
    const float cutoff = (time - ub::At<float>(renderer, 0x24)) - 1.e-5f;
    const float real = ub::At<float>(renderer, 0x28);
    const auto* entries = ub::At<uint8_t*>(scene, 0xE18);
    const unsigned* a = live.Words();
    const unsigned* b = visible.Words();
    for (unsigned base = 0; base < unsigned(live.count); base += 32) {
        unsigned pending = a[base / 32] & b[base / 32];
        while (pending) {
            unsigned long bit;
            _BitScanForward(&bit, pending);
            pending &= pending - 1;
            if (base + bit >= unsigned(live.count)) break;
            const auto* entry = entries + 0x38 * (base + bit);
            void* info = ub::At<void*>(entry, 0);
            if (cutoff > ub::At<float>(info, 0xA4)) ub::At<volatile float>(info, 0xA8) = time;
            ub::At<volatile float>(info, 0xA4) = time;
            void* component = ub::At<void*>(entry, 8);
            if (state && hidden(state, nullptr, component, real)) continue;
            ub::At<volatile float>(component, 0x1B0) = time;
            if (void* owner = ub::At<void*>(info, 0x10)) {
                if (owners) owners->items[owners->count++] = owner;
                ub::At<volatile float>(owner, 0xA8) = time;
            }
            if (void* light = ub::At<void*>(info, 0x60)) ub::At<volatile float>(light, 0x5C) = time;
        }
    }
    if (history) publish(history, nullptr, owners);
    return true;
}
void __fastcall Finish(void* renderer, void* edx) {
    if (FinishView(renderer, (HiddenFn)0x103ACA0, (PublishFn)0xBBFFA0)) g_walks.Add();
    else { g_fallback.Add(); oFinish(renderer, edx); }
}

bool Matches(uintptr_t at, unsigned length, uint32_t want) {
    uint32_t hash = 2166136261u;
    for (unsigned i = 0; i < length; ++i) hash = (hash ^ ub::Global<uint8_t>(at + i)) * 16777619u;
    if (hash == want) return true;
    ub::Log("SKIP LessRenderWork: unexpected bytes at %08X", unsigned(at));
    return false;
}

bool g_rateOn, g_meshOn, g_actorsOn;
bool Early() {
    if (ub::CfgBool("Render", "VisibleRequeryRate", true)
        && Matches(0xCE8120, 0xE, 0xA9E8A2AF) && Matches(0x103B818, 0x5D, 0xA929D2BF)) {
        uint8_t load[6] = {0xE8, 0, 0, 0, 0, 0x90};
        uintptr_t rel = uintptr_t(Threshold) - (0x103B850 + 5);
        memcpy(load + 1, &rel, 4);
        g_rateOn = ub::PatchCall(0xCE8122, 0xCE6C80, (void*)Render, "main render clock")
                && ub::PatchBytes(0x103B850, load, "\xD9\x82\x64\x03\x00\x00", 6, "visible requery chance");
    }
    if (ub::CfgBool("Render", "ReuseParticleDeclarations", true)
        && Matches(0xD95E50, 0x199, 0x776D74E3) && Matches(0x1C67DAC, 0x1C, 0x3AF189CB)
        && Matches(0xB802B0, 0x37, 0x929863F4) && Matches(0x109D5A0, 0x334, 0x7A1BA098)
        && Matches(0xB347F0, 0xBA, 0x065F4A1D) && Matches(0xB34990, 0x39C, 0xE185CC02)
        && Matches(0xB348B0, 0x6D, 0x891782D5) && Matches(0x18B5D90, 0x185, 0x8BE263A9)) {
        // mov ecx,eax / mov edx,esi / call Mesh. ESI and EDI are popped after InitResource.
        uint8_t call[9] = {0x8B, 0xC8, 0x8B, 0xD6, 0xE8};
        uintptr_t rel = uintptr_t(Mesh) - 0xD95FD2;
        memcpy(call + 5, &rel, 4);
        g_meshOn = ub::PatchBytes(0xD95FC9, call, "\xF3\xA5\x8B\xC8\xE8\xDE\xA2\xDE\xFF", 9, "mesh particle declarations");
    }
    if (ub::CfgBool("Render", "LazyActorVisibility", true)
        && Matches(0xCE67A0, 0x3C9, 0x84FD24AD) && Matches(0x103ACA0, 0x4E, 0x31EA2332)
        && Matches(0xBBFF20, 0x7E, 0x3278A3F4) && Matches(0xBBFFA0, 0x78, 0x11BFB89C)
        && Matches(0xBBEC70, 0x2F, 0xD81062D5) && Matches(0xCE4930, 0x46, 0xC4C0E4B8)
        && Matches(0x1C5491C, 8, 0xA7205D67) && Matches(0xCDC180, 0xD9, 0x660C1C11)) {
        g_actorsOn = ub::HookFn(0xBBFF20, (void*)Lookup, (void**)&oLookup, "\x6A\xFF\x68\x98\x71\x97\x01", 7, "actor visibility request")
                  && ub::HookFn(0xCE67A0, (void*)Finish, (void**)&oFinish, "\x55\x8B\xEC\x83\xE4\xF8", 6, "actor visibility list");
    }
    ub::Log("LessRenderWork: VisibleRequeryRate=%d ReuseParticleDeclarations=%d LazyActorVisibility=%d", g_rateOn, g_meshOn, g_actorsOn);
    return true;
}
void Report(float) {
    static unsigned ticks, interval = 1000;
    if (++ticks < interval) return;
    ticks = 0;
    if (interval < 10000) interval *= 10;
    if (g_rateOn) ub::Log("LessRenderWork: %u visible chances scaled in %u main renders", g_scaled.Get(), g_frames.Get());
    if (g_meshOn) ub::Log("LessRenderWork: mesh declarations reused %u, stock path %u", g_reused.Get(), g_stock.Get());
    if (g_actorsOn) ub::Log("LessRenderWork: actor views compact %u, stock %u, requested %d", g_walks.Get(), g_fallback.Get(), g_requested.load());
}
} // namespace
UB_MODULE(lessRenderWork, "LessRenderWork", Early, nullptr, nullptr, Report);
