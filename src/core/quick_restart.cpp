// The original stands still for a whole second at every restart after a death: 0x11C6360 cancels all textures that are being loaded, waits for the
// render thread and then sleeps for 1.0 s (0x11C6471) before it clears the level. The second only covers the reads from the disk that were under
// way: nothing else in that function waits for them. PendingMipChangeRequestStatus of a texture is 2 plus the number of its open reads, so the wait
// can end as soon as no texture has more than 2. It is never longer than the original's.
#include "script.h"
#include <vector>
namespace {
constexpr unsigned kStatus = 0xF4; constexpr LONG kReadsDone = 2;
using SleepFn = void(__cdecl*)(float); const SleepFn gameSleep = (SleepFn)0x10ED040;
void* g_texture;                                                            // class Engine.Texture2D
bool Reading(const void* t) { return InterlockedCompareExchange((volatile LONG*)((char*)t + kStatus), 0, 0) > kReadsDone; }
void __cdecl WaitForReads(float seconds) {                                  // in place of the game's Sleep, game thread: no object can go away meanwhile
    if (!g_texture) { gameSleep(seconds); return; }
    const double begin = ub::Now(); std::vector<void*> open;
    try {
        ub::EachObject([](void* o, void* list) { if (ub::IsA(o, g_texture) && Reading(o)) ((std::vector<void*>*)list)->push_back(o); }, &open);
    } catch (const std::exception&) {
        static ub::MemoryWarning low; low("quick restart");
        return gameSleep(seconds);
    }
    const size_t all = open.size();
    while (!open.empty() && ub::Now() - begin < seconds) { if (Reading(open.back())) Sleep(1); else open.pop_back(); }
    ub::Log("restart: waited %.1f ms for %u textures instead of %.0f ms%s", (ub::Now() - begin) * 1000, (unsigned)all, seconds * 1000, open.empty() ? "" : ", some still open");
}
bool Early() { return ub::CfgBool("Core", "QuickRestart", true) && ub::PatchCall(0x11C6471, 0x10ED040, (void*)WaitForReads, "pause at a restart"); }
void Ready() { g_texture = ub::FindObject("Class", "Engine.Texture2D"); if (!g_texture) ub::Log("restart: no texture class, the pause stays"); }
}
UB_MODULE(quickRestart, "QuickRestart", Early, Ready, nullptr, nullptr);
