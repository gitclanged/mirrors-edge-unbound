// A crash of the original while a level loads: the render thread asks twice for the world's settings, to multiply the brightness of the picture by two of
// them (0x12D4419 and 0x12D442A), without locking anything. When the game thread takes the world away between the two, the second answer is
// nothing, and reading from it ends the game. Seen once in some hundreds of starts. Without a world the numbers of the last picture count.
#include "../core/core.h"
namespace {
constexpr int kA = 0xC40, kB = 0xC44; alignas(16) char g_last[kB + 4];                                     // stands in for the settings: only these two are read
ub::Counter g_missing;
void* __fastcall Settings(char* world) {                                                                  // in place of UWorld::GetWorldInfo (0xB822C0), render thread
    __try {
        char* level = world ? ub::At<char*>(world, 0x50) : nullptr; char** actors = level ? ub::At<char**>(level, 0x3C) : nullptr;
        if (char* info = actors ? actors[0] : nullptr) {
            const float dt = ub::Shared().pictureDelta.load(std::memory_order_relaxed);
            ub::At<float>(g_last, kA) = dt > 0 ? dt : ub::At<float>(info, kA);
            ub::At<float>(g_last, kB) = ub::At<float>(info, kB);
            return g_last;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    g_missing += 1; return g_last;
}
bool Early() {
    ub::At<float>(g_last, kA) = ub::At<float>(g_last, kB) = 1;
    return ub::PatchCall(0x12D442A, 0xB822C0, (void*)Settings, "world settings, second time") && ub::PatchCall(0x12D4419, 0xB822C0, (void*)Settings, "world settings, first time");
}
void PostTick(float) { static unsigned seen; if (const unsigned n = g_missing.Since(seen)) ub::Log("world change: %u pictures drawn without a world", n); }
}
UB_MODULE(worldChange, "WorldChange", Early, nullptr, nullptr, PostTick);
