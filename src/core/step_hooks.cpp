// A stock world step must reach the original movement code even in slow
// motion, where the actor receives a *dilated* dt. Record the patches the
// loader actually installed, including disabled or partially installed sets.
// No checks in the movement, VM or frame hot paths.
#include "step_hooks.h"
#include "../../third_party/minhook/include/MinHook.h"
#include <cstring>

namespace ub::steps {
namespace {
struct Change {
    uintptr_t at;
    size_t size;
    bool detour;
    uint8_t stock[16], variable[16];
};
Change changes[160];
int count;
bool recording, clocks, matrices, incomplete, stock;
bool Queue(bool enable) {
    for (int i = 0; i < count; ++i) if (changes[i].detour) {
        void* p = (void*)changes[i].at;
        if ((enable ? MH_QueueDisableHook(p) : MH_QueueEnableHook(p)) != MH_OK) return false;
    }
    return MH_ApplyQueued() == MH_OK;
}
bool Set(const Change& c, bool enable) {
    return PatchBytes(c.at, enable ? c.stock : c.variable, enable ? c.variable : c.stock, c.size, "Engine62 rate selection");
}
}
void Installing(const char* name) {
    // Rate also owns the frame timer and the fence, which stay active.
    clocks = name && !strcmp(name, "Rate");
    matrices = name && !strcmp(name, "FastTick");
    recording = clocks || matrices;
    static const char* const modules[] = {"PawnPhysics", "PawnMoves", "NativeMoves", "Look", "Turning",
        "Smoothing", "EngineRates", "AI", "PhysicsRate", "SmoothAnimation", "StockWindows", "MoveTiming"};
    if (name) for (auto entry : modules) if (!strcmp(entry, name)) { recording = true; break; }
}
bool Recording() { return recording; }
void Remember(uintptr_t at, const void* before, size_t size, bool detour) {
    // Restore the game's single-precision additions to WorldInfo clocks.
    // A different rounding path affects race times and timed aim changes.
    if (clocks && at != 0xB5BA58 && at != 0xB5B9B9 && at != 0xB5B9D4) return;
    // Fused products and the SIMD inverse can round collision transforms
    // differently. Keep FastTick's VM, streaming and pose hooks installed.
    if (matrices && at != 0x4465B0 && at != 0x44A940) return;
    // Shared script dispatch, view histories and audio run per picture.
    if (at == 0x114AB09 || at == 0xCE2B11 || at == 0xCE3596 || at == 0xB6B408 || at == 0xB6F5B1) return;
    if (!before || !size || size > sizeof changes[0].stock || count == _countof(changes) ||
        (detour && Global<uint8_t>(at) != 0xE9)) { incomplete = true; return; }
    Change& c = changes[count++];
    c.at = at; c.size = size; c.detour = detour;
    memcpy(c.stock, before, size);
    memcpy(c.variable, (void*)at, size);
}
bool Stock(bool enable) {
    if (stock == enable) return true;
    if (incomplete || recording) { Log("SKIP Engine62: incomplete rate patch list"); return false; }
    for (int i = 0; i < count; ++i) {
        const Change& c = changes[i];
        if (memcmp((void*)c.at, stock ? c.stock : c.variable, c.size)) {
            Log("SKIP Engine62: rate patch changed at %08X", unsigned(c.at));
            return false;
        }
    }
    // The inline sites belong to the game thread. Batch the detours into
    // one MinHook transaction so a live change never suspends per site.
    const double begin=Now();
    int done = 0;
    while (done < count && (changes[done].detour || Set(changes[done], enable))) ++done;
    const double queued=Now();
    if (done != count || !Queue(enable)) {
        bool restored = Queue(stock);
        while (done) {
            const Change& c = changes[--done];
            if (!c.detour) restored &= Set(c, stock);
        }
        Log("ERROR Engine62 rate selection failed, restored %d", restored);
        return false;
    }
    StockScripts(enable);
    stock = enable;
    Log("Engine62: %d rate sites on %s timing, %.2f ms inline, %.2f ms hooks",
        count, stock ? "original" : "per-picture", (queued-begin)*1000, (Now()-queued)*1000);
    return true;
}
} // namespace ub::steps
