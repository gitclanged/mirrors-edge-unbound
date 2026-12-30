// DOFAndBloom constructor, after choosing the volume or the effect's own BloomScale.
// The game's separate "bloom disabled" branch still clears the result afterwards.
#include "../core/core.h"
#include <cstdlib>
#include <cstring>

namespace {
float strength = 1;
bool installed;
constexpr uintptr_t store = 0xFDB470;
constexpr char original[] = "\xF3\x0F\x11\x46\x34";

// Preserve the test of the volume pointer in EFLAGS. No other shader parameter changes.
__declspec(naked) void Scale() {
    __asm {
        mulss xmm0, strength
        movss dword ptr [esi+34h], xmm0
        ret
    }
}

bool Set(int percent) {
    if (percent < 0 || percent > 200 || percent % 10) percent = 100;
    bool active = percent != 100;
    if (active != installed) {
        uint8_t call[5] = {0xE8};
        uintptr_t rel = (uintptr_t)Scale - (store + sizeof call);
        memcpy(call + 1, &rel, sizeof rel);
        // Only the game thread builds proxies. Restore the stock store at 100%.
        if (active) {
            if (!ub::PatchBytes(0xFDB470, call, "\xF3\x0F\x11\x46\x34", 5, "bloom strength")) return false;
        } else if (!ub::PatchBytes(store, original, call, sizeof call, "restore bloom")) return false;
        installed = active;
    }
    strength = percent / 100.f;
    return true;
}
void Ready() {
    if (Set(ub::CfgInt("Graphics", "Bloom", 100)))
        ub::RegisterMenuSetting("Graphics", "Bloom", [](const char* v) { Set(atoi(v)); });
}
} // namespace
UB_MODULE(bloom, "Bloom", nullptr, Ready, nullptr, nullptr);
