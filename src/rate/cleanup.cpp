// Run just before Smooth considers bringing the periodic search forward.
// A still camera does not mean the next mouse count can wait. While playing
// with ample headroom, let a pause, death or travel reclaim the objects.
// Only adjust the timer. The engine still owns every mark and destruction.
#include "../core/script.h"
#include <algorithm>

namespace {
using ub::At;
using ub::Global;
using Bytes = unsigned long long;
constexpr Bytes reserve = 1024ull << 20;
constexpr int maxObjects = 65536, maxGrowth = 2048;
DWORD gameThread;
void *gameClass, *menuClass, *controllerClass, *pawnClass;
#ifndef UB_RELEASE
bool trace;
#endif

struct Budget {
    void* world{};
    int least = maxObjects;
    float floor{};
    bool blocked{};
    bool due(void* owner, float elapsed, float interval) {
        if (!(interval >= .25f && interval <= 3600.f)) { *this = {}; return false; }
        if (owner != world || elapsed < floor) *this = {owner};
        if (blocked || !(elapsed > .9f * interval)) return false;
        // ForceGarbageCollection sets elapsed above the interval even for
        // a non-full purge. Latch it in case Smooth nudges it back under
        // the interval during motion. A timer reset starts another cycle.
        floor = .9f * interval;
        blocked = elapsed > interval;
        return !blocked;
    }
    bool allow(int slots, int first, int vacant, Bytes free) {
        // Num includes the reserved prefix and recycled slots. The engine
        // pops an index from the free list at 0x1105D20 before growing Num.
        if (first < 0 || slots <= first || vacant < 0 || vacant >= slots - first) return false;
        const int objects = slots - first - vacant;
        least = std::min(least, objects);
        return objects < maxObjects && objects - least < maxGrowth && free > reserve;
    }
} budget;

bool Streaming(const void* info) {
    const int n = At<int>(info, 0xBF0);
    if (n < 0 || n > 4096) return true;
    auto parts = n > 0 ? At<void* const*>(info, 0xBEC) : nullptr;
    if (n > 0 && !parts) return true;
    for (int i = 0; i < n; ++i) {
        const void* part = parts[i];
        if (!part) continue;
        const unsigned flags = At<unsigned>(part, 0x60);
        if (((flags & 0x180) && !At<void*>(part, 0x44)) || (flags & 0x101) == 0x100) return true;
    }
    return false;
}

bool Playing(void* world, void* engine) {
    if (At<int>(world, 0x188) || (At<unsigned>(engine, 0x454) & 1) ||
        Global<int>(0x1FFB250) || Global<int>(0x1FFBCA8) ||
        Global<int>(0x204A378) || Global<int>(0x204A300) || Global<int>(0x204A308)) return false;
    auto level = At<void*>(world, 0x50);
    auto actors = level && At<int>(level, 0x40) > 0 ? At<void**>(level, 0x3C) : nullptr;
    auto info = actors ? actors[0] : nullptr;
    if (!info || (At<unsigned>(info, 0x1D0) & 0x182300) != 0x200 || At<void*>(info, 0xC54) || Streaming(info)) return false;
    // The main menu also derives from TdSPGame and has a local pawn.
    auto game = At<void*>(info, 0xCC4);
    if (!ub::IsA(game, gameClass) || ub::IsA(game, menuClass)) return false;
    auto players = At<int>(engine, 0x2C0) == 1 ? At<void**>(engine, 0x2BC) : nullptr;
    auto pc = players && players[0] ? At<void*>(players[0], 0x40) : nullptr;
    return ub::IsA(pc, controllerClass) && At<void*>(pc, 0x2D0) && ub::IsA(At<void*>(pc, 0x1C0), pawnClass);
}

void Tick(float) {
    if (GetCurrentThreadId() != gameThread) return;
    auto world = Global<void*>(0x1FFBCA4);
    auto engine = Global<void*>(0x1FF8B20);
    if (!world || !engine) { budget = {}; return; }
    float& elapsed = At<float>(world, 0x184);
    const float interval = At<float>(engine, 0x2B4);
    if (!budget.due(world, elapsed, interval)) return;
#ifndef UB_RELEASE
    const double start = trace ? ub::Now() : 0;
#endif
    if (!Playing(world, engine)) { budget.blocked = true; return; }
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    // Recheck once per game second (sooner for short intervals). Once under
    // pressure, hand this entire cycle back to the existing scheduler.
    budget.floor = .9f * interval - std::min(1.f, .89f * interval);
    budget.blocked = !GlobalMemoryStatusEx(&m) || !budget.allow(Global<int>(0x204A348),
        Global<int>(0x204A310), Global<int>(0x204A354), m.ullAvailVirtual);
    if (!budget.blocked) elapsed = budget.floor;
#ifndef UB_RELEASE
    if (trace) ub::Log("cleanup budget: held %d free %u MB us %.1f qpc %.9f",
        !budget.blocked, (unsigned)(m.ullAvailVirtual >> 20), (ub::Now() - start) * 1e6, start);
#endif
}

bool Early() {
    return ub::CfgBool("Modules", "Smooth", true) && ub::CfgBool("Smooth", "SearchUnusedWhenStill", true) &&
        ub::Same(0xB5C41B, "\xF3\x0F\x10\x80\xB4\x02\x00\x00\xF3\x0F\x10\x8F\x84\x01\x00\x00", 16, "cleanup interval") &&
        ub::Same(0xB5C43B, "\xE8\x40\x89\xFF\xFF", 5, "periodic cleanup") &&
        ub::Same(0x1105D20, "\xA1\x54\xA3\x04\x02", 5, "object free list") &&
        ub::Same(0x1131913, "\x8B\x35\x10\xA3\x04\x02\x8B\x1D\x48\xA3\x04\x02", 12, "object range");
}
void Ready() {
#ifndef UB_RELEASE
    trace = ub::CfgBool("Harness", "CleanupTiming", false);
#endif
    gameClass = ub::FindObject("Class", "TdGame.TdSPGame");
    menuClass = ub::FindObject("Class", "TdGame.TdMenuGameInfo");
    controllerClass = ub::FindObject("Class", "TdGame.TdPlayerController");
    pawnClass = ub::FindObject("Class", "TdGame.TdPlayerPawn");
    auto engine = ub::FindObject("Class", "Engine.Engine");
    auto info = ub::FindObject("Class", "Engine.WorldInfo");
    auto player = ub::FindObject("Class", "Engine.LocalPlayer");
    gameThread = 0;
    if (gameClass && menuClass && pawnClass &&
        ub::FieldOffset(engine, "TimeBetweenPurgingPendingKillObjects") == 0x2B4 &&
        ub::FieldOffset(engine, "GamePlayers") == 0x2BC && ub::FieldOffset(player, "Actor") == 0x40 &&
        ub::FieldOffset(info, "bBegunPlay") == 0x1D0 && ub::FieldOffset(info, "Pauser") == 0xC54 &&
        ub::FieldOffset(info, "Game") == 0xCC4 && ub::FieldOffset(controllerClass, "Pawn") == 0x1C0 &&
        ub::FieldOffset(controllerClass, "PlayerCamera") == 0x2D0) gameThread = GetCurrentThreadId();
    else ub::Log("SKIP cleanup timer: unknown engine or player layout");
}
} // namespace
UB_MODULE(cleanupTimer, "CleanupTimer", Early, Ready, Tick, nullptr);
