// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// The pause at a restart: the call in the game's own code, and when the wait in its place ends.
#include "game_image.h"
#include "../src/core/script.cpp"
#include "../src/core/quick_restart.cpp"
#include <thread>
static float g_slept; static void __cdecl OldSleep(float s) { g_slept = s; }
struct Object { alignas(8) char b[0x110]; };
static Object cTexture, cLightMap, cActor, tex[6], actor; static void* table[16];
static LONG& Status(Object& o) { return ub::At<LONG>(o.b, 0xF4); }
static double Run(float s = 1.0f) { const double t = ub::Now(); WaitForReads(s); return (ub::Now() - t) * 1000; }
int main() {
    game::Load();
    // push 1.0, then the call whose target is replaced, then the caller takes the argument off: the replacement must be cdecl with one float
    CHECK(!memcmp((void*)0x11C6464, "\xD9\xE8\x51\xD9\x1C\x24", 6) && *(uint8_t*)0x11C6471 == 0xE8 && 0x11C6476 + *(int*)0x11C6472 == 0x10ED040 && !memcmp((void*)0x11C6476, "\x83\xC4\x04", 3));
    // the game's own test for "is being loaded" in the loop before: status above 1, flag 2 at +0xDC
    CHECK(!memcmp((void*)0x11C63C3, "\xE8", 1) && 0x11C63C8 + *(int*)0x11C63C4 == 0xC060C0);
    Object fake{}; Status(fake) = 1; ub::At<unsigned>(fake.b, 0xDC) = 0;
    CHECK(((unsigned(__thiscall*)(void*))0xC060C0)(&fake) == 0 && ub::At<unsigned>(fake.b, 0xDC) == 0);
    game::Jump(0x10ED040, (void*)OldSleep);
    CHECK(Run() < 100 && g_slept == 1.0f);                                  // class unknown: the original pause
    g_texture = &cTexture; g_slept = 0; ub::At<void*>(cLightMap.b, 0x3C) = &cTexture;                                 // LightMapTexture2D is a Texture2D
    int n = 0; for (Object& t : tex) { ub::At<void*>(t.b, 0x34) = &t == &tex[3] ? &cLightMap : &cTexture; table[n++] = &t; table[n++] = nullptr; }
    ub::At<void*>(actor.b, 0x34) = &cActor; Status(actor) = 999; table[n++] = &actor;                                 // something else at that place
    ub::Global<void**>(0x204A344) = table; ub::Global<int>(0x204A348) = n;
    for (Object& t : tex) Status(t) = 0;
    Status(tex[1]) = 1; Status(tex[2]) = 2; CHECK(Run() < 20);              // nothing is read: no pause
    Status(tex[0]) = 5; Status(tex[3]) = 3;                                 // two still read, the last one ends after 60 ms, more on a busy PC (the original pause is 1000)
    std::thread io([] { for (int i = 0; i < 3; ++i) { Sleep(20); InterlockedDecrement(&Status(tex[0])); if (!i) InterlockedDecrement(&Status(tex[3])); } });
    const double ms = Run(); io.join(); CHECK(ms > 45 && ms < 600 && Status(tex[0]) == 2);
    Status(tex[5]) = 3; const double stuck = Run(.2f); CHECK(stuck >= 199 && stuck < 600);                            // never longer than the original
    CHECK(g_slept == 0); printf("quick restart: 0 failures (%.0f ms for reads of 60, %.0f of at most 200)\n", ms, stuck); return 0;
}
