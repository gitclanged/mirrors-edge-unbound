// Curtains, tarps and flags must not hold up the frame.
//
// The game has a separate physics compartment for cloth and creates it on every PC, but only puts cloth into it when a PhysX card is
// present. Without one, all cloth is computed in the main scene, in full, on every rendered frame, and the game thread waits for it.
// Here cloth always goes into the compartment, computed on the CPU when there is no card. src/phys/effects.cpp sets its clock.
#include "../core/core.h"

namespace {
uint32_t g_flags; int g_moved;
int __cdecl UseCompartment() {
    int card = ((int(__cdecl*)())0xF8C2B0)();
    g_flags = card ? 0x2000 : 0;                              // NX_CLF_HARDWARE
    if (++g_moved == 1) ub::Log("cloth: computed beside the main scene%s", card ? " on the PhysX card" : "");
    return 1;
}
// In place of "or [esp+130h], 2000h" on the cloth description. EAX = compartment, EDX free.
__declspec(naked) void ClothFlags() {
    __asm {
        mov edx, g_flags
        or [esp + 134h], edx
        ret
    }
}
bool Early() {
    if (!ub::CfgBool("Physics", "ClothOffGameThread", true)) return true;
    uint8_t call[11]; memset(call, 0x90, sizeof call); call[0] = 0xE8; uint32_t rel = (uint32_t)ClothFlags - (0xD4C4FB + 5); memcpy(call + 1, &rel, 4);
    if (!ub::PatchBytes(0xD4C4FB, call, "\x81\x8C\x24\x30\x01\x00\x00\x00\x20\x00\x00", 11, "cloth flags")) return false;
    // Without the second patch cloth marked "no compartment" stays in the main scene.
    if (ub::CfgBool("Physics", "AllClothOffGameThread", true)) ub::PatchBytes(0xD4C4F2, "\x90\x90", "\x74\x19", 2, "cloth compartment choice");
    return ub::PatchCall(0xD4C4E2, 0xF8C2B0, (void*)UseCompartment, "cloth compartment");
}
} // namespace
UB_MODULE(cloth, "ClothPhysics", Early, nullptr, nullptr, nullptr);
