// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Exercise the timer with the real engine request, the mod's accumulation
// and fake player/world data. Nothing in the test invokes a collector.
#include "game_image.h"
#include "../src/core/script.cpp"
#include "../src/rate/loading.cpp"

static unsigned long long room = 1500ull << 20;
static int queries;
static BOOL ReadRoom(MEMORYSTATUSEX* m) {
    ++queries;
    m->ullAvailVirtual = room;
    return room != 0;
}
#define GlobalMemoryStatusEx ReadRoom
#include "../src/rate/cleanup.cpp"
#undef GlobalMemoryStatusEx

namespace ub {
bool Same(uintptr_t site, const void* bytes, size_t size, const char*) {
    return !memcmp((void*)site, bytes, size);
}
} // namespace ub

int main() {
    game::Load();
    CHECK(Early());
    for (auto address : {0xB5C41B, 0xB5C43B, 0x1105D20, 0x1131913}) {
        auto& byte = Global<unsigned char>(address);
        byte ^= 1;
        CHECK(!Early());
        byte ^= 1;
    }
    Budget b;
    CHECK(!b.due(&b, 54, 60) && b.due(&b, 54.01f, 60) && b.due(&b, 60, 60));
    CHECK(!b.due(&b, 1, 0) && !b.due(&b, 0, -1));
    CHECK(!b.due(&b, .24f, .249f) && !b.due(&b, .0095f, .01f) && !b.due(&b, 1e-45f, 1e-45f));
    CHECK(!b.due(&b, .225f, .25f) && b.due(&b, .226f, .25f));
    CHECK(!b.due(&b, 3240.f, 3600.f) && b.due(&b, 3240.5f, 3600.f) && !b.due(&b, 3601.f, 3600.f));
    CHECK(!b.due(&b, 3241.f, 3600.01f) && !b.due(&b, 16777216.f, 16777216.f) && !b.due(&b, 9e7f, 1e8f));
    CHECK(!b.due(&b, 61, 60) && !b.due(&b, 58.8f, 60));
    CHECK(!b.due(&b, 0, 60) && b.due(&b, 55, 60));
    CHECK(!b.allow(0, 0, 0, room) && !b.allow(100, -1, 0, room));
    CHECK(!b.allow(100, 80, -1, room) && !b.allow(100, 80, 21, room));
    CHECK(!b.allow(131072, 65536, 0, room));
    CHECK(b.allow(150000, 65536, 20000, room)); // high-water slots, some vacant
    CHECK(!b.allow(150000, 65536, 20000, reserve));
    CHECK(b.allow(150000, 65536, 20000, reserve + 1));

    char world[0x190]{}, engine[0x460]{}, level[0x50]{}, info[0xD00]{};
    char game[0x40]{}, pc[0x300]{}, lp[0x44]{}, pawn[0x40]{};
    void* actors[] = {info};
    void* players[] = {lp};
    Global<void*>(0x1FFBCA4) = world;
    Global<void*>(0x1FF8B20) = engine;
    At<void*>(world, 0x50) = level;
    At<void**>(level, 0x3C) = actors;
    At<int>(level, 0x40) = 1;
    At<unsigned>(info, 0x1D0) = 0x200;
    At<void*>(info, 0xCC4) = game;
    At<void**>(engine, 0x2BC) = players;
    At<int>(engine, 0x2C0) = 1;
    At<void*>(lp, 0x40) = pc;
    At<void*>(pc, 0x2D0) = pc;
    At<void*>(pc, 0x1C0) = pawn;
    gameClass = At<void*>(game, 0x34) = game;
    char menu[0x40]{};
    menuClass = menu;
    At<void*>(menu, 0x3C) = gameClass;
    controllerClass = At<void*>(pc, 0x34) = pc;
    pawnClass = At<void*>(pawn, 0x34) = pawn;
    gameThread = GetCurrentThreadId();
    Global<int>(0x204A348) = 120000;
    Global<int>(0x204A310) = 65536;
    Global<int>(0x204A354) = 3000;
    float& timer = At<float>(world, 0x184);
    float& interval = At<float>(engine, 0x2B4);
    interval = 60;
    timer = 55;
    gameThread = 0;
    Tick(.01f);
    CHECK(timer == 55 && !queries);
    gameThread = GetCurrentThreadId();
    for (int hz : {30, 62, 144, 500, 1000, 4000}) {
        timer = 0;
        queries = 0;
        const float dt = 1.f / hz;
        for (int i = 0; i < hz * 240; ++i) {
            Tick(dt);
            CHECK(timer <= .9f * interval);
            timer = PurgeTime(world, dt);
        }
        CHECK(queries > 170 && queries <= 187);
    }
    // Both forms of the real ForceGarbageCollection request outrank a
    // timer. Pending work and travel must also leave the timer untouched.
    for (int full : {0, 1}) {
        ((void(__stdcall*)(int))0xB51AF0)(full);
        CHECK(timer == 61 && At<int>(world, 0x188) == full);
        Tick(.01f);
        CHECK(timer == 61 && At<int>(world, 0x188) == full);
    }
    At<int>(world, 0x188) = 0;
    // Intervals outside [0.25, 3600] stay completely untouched, including float-ULP forced requests.
    for (float custom : {.01f, .249f, 3600.01f, 99999999.f}) {
        budget = {};
        interval = custom;
        timer = .95f * custom;
        queries = 0;
        Tick(.01f);
        CHECK(timer == .95f * custom && queries == 0);
    }
    budget = {};
    interval = 16777216.f;
    ((void(__stdcall*)(int))0xB51AF0)(0);
    CHECK(timer == 16777216.f);
    queries = 0;
    Tick(.01f);
    CHECK(timer == 16777216.f && queries == 0);
    for (float edge : {.25f, 3600.f}) {
        budget = {};
        interval = edge;
        timer = .95f * edge;
        Tick(.001f);
        CHECK(timer < .9f * edge);
    }
    interval = 60;
    timer = 55;
    for (auto flag : {&At<int>(world, 0x188), &Global<int>(0x1FFB250), &Global<int>(0x1FFBCA8),
                      &Global<int>(0x204A378), &Global<int>(0x204A300), &Global<int>(0x204A308),
                      &At<int>(info, 0xC54)}) {
        budget = {};
        *flag = 1;
        Tick(.01f);
        CHECK(timer == 55);
        *flag = 0;
    }
    budget = {};
    At<unsigned>(engine, 0x454) = 1;
    Tick(.01f);
    CHECK(timer == 55 && budget.blocked);
    budget = {};
    At<unsigned>(engine, 0x454) = 2; // non-loading bits must not block postponement
    Tick(.01f);
    CHECK(timer < 54);
    At<unsigned>(engine, 0x454) = 0;
    for (unsigned mask : {0x100u, 0x2000u, 0x80000u, 0x100000u}) {
        budget = {};
        timer = 55;
        At<unsigned>(info, 0x1D0) = 0x200u | mask;
        Tick(.01f);
        CHECK(timer == 55 && budget.blocked);
    }
    At<unsigned>(info, 0x1D0) = 0x200;
    char streamIdle[0x80]{}, streamActive[0x80]{};
    void* streams[] = {nullptr, streamIdle, streamActive};
    At<void**>(info, 0xBEC) = streams;
    At<int>(info, 0xBF0) = 3;
    At<unsigned>(streamActive, 0x60) = 0x101; // bShouldBeVisible | bIsVisible
    At<void*>(streamActive, 0x44) = level;
    budget = {};
    timer = 55;
    Tick(.01f);
    CHECK(timer < 54);
    for (unsigned pendingFlags : {0x80u, 0x100u}) {
        budget = {};
        timer = 55;
        At<unsigned>(streamActive, 0x60) = pendingFlags;
        At<void*>(streamActive, 0x44) = nullptr;
        Tick(.01f);
        CHECK(timer == 55 && budget.blocked);
    }
    // LoadedLevel exists, bShouldBeVisible set, bIsVisible still 0 (AddToWorld staging).
    budget = {};
    timer = 55;
    At<unsigned>(streamActive, 0x60) = 0x100u;
    At<void*>(streamActive, 0x44) = level;
    Tick(.01f);
    CHECK(timer == 55 && budget.blocked);
    At<void**>(info, 0xBEC) = nullptr;
    At<int>(info, 0xBF0) = 0;
    timer = 55;
    budget = {};
    At<void*>(pc, 0x1C0) = nullptr;
    Tick(.01f);
    CHECK(timer == 55);
    At<void*>(pc, 0x1C0) = pawn;
    budget = {};
    At<void*>(game, 0x34) = menuClass;
    Tick(.01f);
    CHECK(timer == 55 && budget.blocked);
    At<void*>(game, 0x34) = gameClass;
    for (auto available : {0ull, 700ull << 20, reserve}) {
        timer = 0;
        Tick(.01f);
        timer = 55;
        room = available;
        queries = 0;
        Tick(.01f);
        room = reserve + 1;
        Tick(.01f);
        CHECK(timer == 55 && queries == 1); // no retry per frame after pressure
    }
    timer = 0;
    Tick(.01f);
    timer = 55;
    Tick(.01f);
    CHECK(timer < 54);
    Global<int>(0x204A354) -= maxGrowth;
    timer = 55;
    Tick(.01f);
    CHECK(timer == 55 && budget.blocked);
    CHECK(budget.due(level, 55, 60) && !budget.blocked && budget.least == maxObjects);
    puts("cleanup: timer, pressure, object growth and forced requests passed");
}
