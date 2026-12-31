// W13-W16. Only budget work during play. The HUD enables high priority loading
// while it disables player input, and explicit flushes can run inside a tick.
#include "../core/core.h"
#include "engine62.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr float reference = (float)ub::kStockDt;
float wallDt;
// The 20 ms slice, purge and streaming volume delay belong to UWorld.
// StaticTick and adding a level still run once per picture.
float WorldDt() { return ub::Shared().inStep ? engine62::stepDt : wallDt; }
// After a long step the clean-up may take as much as after any slow picture.
float PurgeDt() { return std::min(WorldDt(), 1.0f / 30); }
bool Playing() {
    // At the reference step leave even the stock per-package restart intact.
    if (!(wallDt > 0) || wallDt == reference) return false;
    if (ub::Global<int>(0x1FFB250) || ub::Global<int>(0x1FFBCA8)) return false;
    void* world = ub::Global<void*>(0x1FFBCA4);
    void* engine = ub::Global<void*>(0x1FF8B20);
    if (!world || !engine || (ub::At<unsigned>(engine, 0x454) & 1)) return false;
    void* level = ub::At<void*>(world, 0x50);
    if (!level || !ub::At<int>(level, 0x40)) return false;
    void** actors = ub::At<void**>(level, 0x3C);
    void* info = actors ? actors[0] : nullptr;
    // BegunPlay, excluding Startup and RequestedBlockOnAsyncLoading.
    return info && (ub::At<unsigned>(info, 0x1D0) & 0x2300) == 0x200;
}

// Charge overruns to subsequent slices. Don't bank unused time waiting for IO
// or let a single slow destructor suppress work indefinitely.
struct Slice {
    double debt;
    double allowance(double stock, double dt) const {
        return stock * dt / reference - debt;
    }
    void charge(double available, double cost, double stock) {
        debt = std::clamp(cost - available, 0.0, stock);
    }
};
Slice normal, priority, purge;
double deadline, spent;
using ProcessFn = void(__cdecl*)(int, float);
using PackageFn = int(__fastcall*)(void*, void*, int, float);
ProcessFn process, collect;
PackageFn packageTick;

int __fastcall Package(void* self, void* edx, int limited, float seconds) {
    if (limited && deadline) {
        double left = deadline - ub::Now();
        if (left <= 0) return 0; // unfinished, leave the head in the queue
        seconds = std::min(seconds, (float)left);
    }
    return packageTick(self, edx, limited, seconds);
}

void __cdecl Async(int limited, float seconds) {
    // Leave the separate 3 ms map transition path alone. The 20 ms world
    // request is additional to StaticTick and cannot sustain 1.24 CPU s/s.
    if (!ub::Global<int>(0x204A378)) { normal.debt = priority.debt = 0; return; }
    ub::slow::Scope step(ub::Shared().watch.game, limited ? "streaming" : "streaming flush");
    double outer = deadline;
    deadline = 0;
    if (!limited || (seconds != .005f && seconds != .020f) || !Playing()) {
        process(limited, seconds);
    } else {
        Slice& slice = seconds == .005f ? normal : priority;
        double dt = seconds == .020f ? std::min(WorldDt(), reference) : wallDt;
        double available = slice.allowance(seconds, dt);
        if (available <= 0) slice.charge(available, 0, seconds);
        else {
            double start = ub::Now();
            deadline = start + available;
            process(limited, (float)available);
            double cost = ub::Now() - start;
            spent += cost;
            slice.charge(available, cost, seconds);
        }
    }
    deadline = outer;
}

void __cdecl Purge(int limited, float seconds) {
    if (!ub::Global<int>(0x204A308)) { purge.debt = 0; return; }
    ub::slow::Scope step(ub::Shared().watch.game, "object purge");
    if (!limited || !Playing()) return collect(limited, seconds);
    double available = purge.allowance(seconds, PurgeDt());
    double start = ub::Now();
    if (available > 0) collect(limited, (float)available);
    // Stock checks time every 10 or 100 objects. Never interrupt destruction.
    double cost = ub::Now() - start;
    spent += cost;
    purge.charge(available, cost, seconds);
}

// UWorld::Tick uses game time for the purge interval, including dilation.
// Only replace its addition, retaining forced eligibility and resets.
struct PurgeClock {
    void* world;
    double sum;
    float wrote;
    float step(void* owner, float cur, float dt) {
        if (world != owner || cur != wrote) { world = owner; sum = cur; }
        sum += dt;
        return wrote = (float)sum;
    }
};
PurgeClock purgeClock;
float __cdecl PurgeTime(void* world, float dt) {
    return purgeClock.step(world, ub::At<float>(world, 0x184), dt);
}
// EDI = world, XMM0 = game dt. Only XMM0 is live between the two calls.
__declspec(naked) void PurgeTimeSite() {
    __asm {
        push eax
        movss [esp], xmm0
        push edi
        call PurgeTime
        add esp, 4
        fstp dword ptr [esp]
        movss xmm0, [esp]
        add esp, 4
        ret
    }
}

// Stock AddToWorld permits 5 ms then skips ten streaming calls. Use the
// elapsed time between attempts, including those skipped calls. An unfinished
// level can resume sooner when a small slice is enough, even at low rates.
struct Streaming {
    void* world;
    double elapsed;
    static constexpr double period = 11.0 * reference;
    static constexpr double share = .005 / period;
    static constexpr double combined = .007 / reference + share;
    double grant(double dt) const {
        return world ? elapsed * share : .005 * std::min(dt / reference, 1.0);
    }
    double limit(double dt, double used) const {
        double available = grant(dt);
        // When all three ordinary shares fit in a millisecond, let the
        // level use the remaining room and carry any shortfall forward.
        if (dt * combined <= .001)
            available = std::min(available, std::max(dt * share, .001 - used));
        return std::max(0.0, available);
    }
    bool resume(double dt) const {
        if (dt * combined <= .001) return grant(dt) >= .001 - dt * (.007 / reference);
        return elapsed >= period;
    }
};
Streaming streaming;
double levelMs = 5;
using AddFn = void(__fastcall*)(void*, void*, void*, void*);
AddFn addLevel;
void __fastcall Add(void* world, void* edx, void* stream, void* offset) {
    double saved = levelMs;
    bool play = Playing();
    double start = play ? ub::Now() : 0;
    levelMs = play ? streaming.limit(wallDt, spent) * 1000 : 5;
    // The initial actor pass and individual stage calls are indivisible.
    // Keep all stage indices and final visibility changes in the original.
    addLevel(world, edx, stream, offset);
    void* level = play ? ub::At<void*>(stream, 0x44) : nullptr;
    double cost = play ? ub::Now() - start : 0;
    spent += cost;
    if (play && level && ub::At<int>(level, 0x1FC)) {
        double credit = streaming.world ? streaming.grant(wallDt) : levelMs * .001;
        double carry = credit - std::max(cost, levelMs * .001);
        // A large indivisible stage may overrun. Limit repayment to one
        // millisecond so the next visibility operation cannot starve.
        streaming = { world, std::max(-.001, carry) / Streaming::share };
    } else streaming = {};
    levelMs = saved;
}

void BeginLoading(float dt) {
    spent = 0;
    wallDt = std::min(dt, 1.0f / 30);
    if (!streaming.world) return;
    if (streaming.world != ub::Global<void*>(0x1FFBCA4) || !Playing()) {
        streaming = {};
        return;
    }
    streaming.elapsed = std::min(streaming.elapsed + wallDt, Streaming::period + wallDt);
    int& cooldown = ub::Global<int>(0x1FFBD54);
    if (streaming.elapsed <= 0 && cooldown == 0) cooldown = 1;
    else if (streaming.resume(wallDt) && cooldown > 0) cooldown = 0;
}
void EndLoading(float) { wallDt = 0; }

// Positive delays are measured only on eligible volume evaluations. Leave
// debug disable/re-enable and the first evaluation after expiry to the game.
struct VolumeDelay {
    void* world;
    int wrote;
    double left;
    int advance(void* owner, int count, double dt) {
        if (world != owner || count != wrote) left = count * (double)reference;
        world = owner;
        left = std::max(0.0, left - dt);
        return wrote = (int)std::ceil(left / reference);
    }
};
VolumeDelay volume;
using VolumeFn = void(__fastcall*)(void*, void*, void*);
VolumeFn evaluate;
void __fastcall Volumes(void* world, void* edx, void* position) {
    int& count = ub::At<int>(world, 0x244);
    const float dt = WorldDt();
    if (count > 0 && dt > 0) count = volume.advance(world, count, dt);
    else { volume = {}; evaluate(world, edx, position); }
}

bool InstallLoading() {
    // The five x87 loads keep reading the original value until Add is hooked.
    void* ms = &levelMs;
    uint8_t load[] = {0xDD, 0x05, 0, 0, 0, 0};
    memcpy(load + 2, &ms, sizeof ms);
    const char limit[] = "\xDD\x05\x10\x12\xAA\x01";
    bool level = ub::PatchBytes(0xB815DF, load, limit, 6, "stream stage");
    level &= ub::PatchBytes(0xB84AC5, load, limit, 6, "stream actors");
    level &= ub::PatchBytes(0xB84B55, load, limit, 6, "stream components");
    level &= ub::PatchBytes(0xB84C26, load, limit, 6, "stream physics");
    level &= ub::PatchBytes(0xB84EF9, load, limit, 6, "stream final stage");
    if (level) ub::HookFn(0xB848A0, (void*)Add, (void**)&addLevel, "\x55\x8B\xEC\x83\xE4\xC0", 6, "AddToWorld");
    if (ub::HookFn(0x112D7D0, (void*)Package, (void**)&packageTick, "\x55\x8B\xEC\x83\xE4\xF8", 6, "package deadline")) {
        ub::HookFn(0x112D940, (void*)Async, (void**)&process, "\x53\x8B\x5C\x24\x08\x56", 6, "async loading");
    }
    ub::HookFn(0x112F9D0, (void*)Purge, (void**)&collect, "\x55\x8B\xEC\x83\xE4\xF8", 6, "incremental purge");
    uint8_t timer[] = {0xE8, 0, 0, 0, 0, 0x90, 0x90, 0x90};
    uintptr_t rel = (uintptr_t)PurgeTimeSite - 0xB5C402;
    memcpy(timer + 1, &rel, sizeof rel);
    ub::PatchBytes(0xB5C3FD, timer, "\xF3\x0F\x58\x87\x84\x01\x00\x00", 8, "purge interval clock");
    ub::HookFn(0xB5B110, (void*)Volumes, (void**)&evaluate, "\x55\x8B\xEC\x83\xE4\xF8", 6, "stream volume delay");
    return true; // independent hooks need the frame callbacks even if another failed
}
} // namespace
UB_MODULE(loading, "Loading", InstallLoading, nullptr, BeginLoading, EndLoading);
