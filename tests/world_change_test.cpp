// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// The two lookups of the world's settings in the game's own code: with a world, without one, and with one that disappears between them.
#include "game_image.h"
#include "../src/render/world_change.cpp"
static char info[0x1000], level[0x100], world[0x100]; static void* actors[1];
static float g_product;
__declspec(naked) static float __cdecl Run() {                              // 0x12D440F to 0x12D443B, with 7 in place of the value without a world
    static const float seven = 7;
    __asm {
        push ebx
        movss xmm0, seven
        mov eax, 0x12D440F
        call eax
        movss g_product, xmm0
        pop ebx
        fld g_product
        ret
    }
}
int main() {
    game::Load(); *(uint8_t*)0x12D443B = 0xC3;                               // return right behind it
    ub::At<void*>(world, 0x50) = level; ub::At<void*>(level, 0x3C) = actors; actors[0] = info; ub::At<float>(info, 0xC40) = 3; ub::At<float>(info, 0xC44) = .5f; ub::Global<void*>(0x1FFBCA4) = world;
    CHECK(Run() == 1.5f); CHECK(Early()); game::Jump(0x12D4419, (void*)Settings, 0xE8); game::Jump(0x12D442A, (void*)Settings, 0xE8); CHECK(Run() == 1.5f);
    ub::Shared().pictureDelta.store(.004f);
    CHECK(Run() == .002f);
    CHECK(ub::At<float>(info, 0xC40) == 3);
    ub::Shared().pictureDelta.store(0);
    CHECK(Run() == 1.5f);
    actors[0] = nullptr; CHECK(Run() == 1.5f); ub::At<void*>(level, 0x3C) = nullptr; CHECK(Run() == 1.5f); ub::At<void*>(world, 0x50) = nullptr; CHECK(Run() == 1.5f);   // freed memory needs the __try, which this test cannot show
    ub::Global<void*>(0x1FFBCA4) = nullptr; CHECK(Run() == 7);
    ub::Global<void*>(0x1FFBCA4) = world; ub::At<void*>(world, 0x50) = level; ub::At<void*>(level, 0x3C) = actors; actors[0] = info; ub::At<float>(info, 0xC40) = 4; CHECK(Run() == 2.0f);
    printf("world change: 0 failures\n"); return 0;
}
