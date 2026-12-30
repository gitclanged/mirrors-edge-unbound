// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#include "../src/phys/particle_refs.cpp"
#include <string>
#include <thread>

namespace ub {
void* hooks[2];
bool Same(uintptr_t at, const void* expect, size_t n, const char*) { return !memcmp((void*)at, expect, n); }
int logged; std::string last;
void Log(const char* f, ...) { char s[400]; va_list a; va_start(a, f); vsnprintf(s, sizeof s, f, a); va_end(a); ++logged; last = s; }
bool watchOnly;
bool CfgBool(const char*, const char*, bool) { return watchOnly; }
void ObjectPath(const void*, char* out, size_t n) { strcpy_s(out, n, "Glass"); }
ModuleReg::ModuleReg(Module*) {}
}
namespace {
struct Object { void* vt; int index; unsigned low, high; char gap[0x18]; void* outer; char name[8]; void* cls; char rest[0x40]; };
static_assert(offsetof(Object, outer) == 0x28 && offsetof(Object, cls) == 0x34);
struct List { void** at; int n, max; };
struct Data { char head[0x8C]; void* mesh; List* levels; int n, max; };
static_assert(offsetof(Data, levels) == 0x90 && offsetof(Data, n) == 0x94);
int made, deleted;
void* __fastcall Made(void* d, void*, int, int, int, int, int, int, int, int, int, int, int) { ++made; return d; }
void __fastcall Deleted(void*, void*) { ++deleted; }
}
namespace ub {
bool HookFn(uintptr_t at, void* fn, void** old, const char* expect, size_t n, const char*) {
    CHECK(!memcmp((void*)at, expect, n));                    // the game's own bytes
    *old = at == 0xD9E120 ? (void*)Made : (void*)Deleted; hooks[at != 0xD9E120] = fn; return true;
}
}
int main() {
    game::Load();
    // Nothing else of the game uses the last places, the first one before a search does get used.
    CHECK(Early());
    using Fn = void(*)();
    auto& begin = *(Fn*)before; auto& end = *(Fn*)after;
    CHECK(!begin && !end);
    ub::logged = 0; Ready(); CHECK(!begin && !end && ub::logged == 1);   // no world to learn from: nothing is changed
    static Object level{}; static char kind[0x40], world[0x60], info[0xC00], streaming[0x50]; static void* actors[1] = { info }; static void* list[1] = { streaming };
    level.cls = kind; At<void*>(world, 0x50) = &level; At<void**>(&level, 0x3C) = actors; At<int>(&level, 0x40) = 1; At<void**>(info, 0xBEC) = list; At<int>(info, 0xBF0) = 1;
    Global<void*>(0x1FFBCA4) = world;
    Ready();
    CHECK(begin == (Fn)Hold && end == (Fn)LetGo);
    // The world with its own level and one that is streamed in; a third level that has left.
    static Object other{}, pool{}; other.cls = kind; pool.outer = &level;
    CHECK(Stays(&level) && !Stays(&other)); At<void*>(streaming, 0x44) = &other; CHECK(Stays(&other)); At<void*>(streaming, 0x44) = nullptr;

    void* table[8]{}; Object o[8]{};
    for (int i = 0; i < 8; ++i) { o[i].index = i; o[i].low = 0x10; table[i] = &o[i]; }
    *(void***)0x204A344 = table; *(int*)0x204A348 = 8;
    auto make = (Make)ub::hooks[0]; auto drop = (Delete)ub::hooks[1];
    void* m1[] = { &o[1], nullptr, &o[2] }; void* m2[] = { &o[2], &o[3], &o[4] };
    List l1[] = { { m1, 3, 3 }, { nullptr, 0, 0 } }, l2[] = { { m2, 3, 3 } };
    Data a{}, b{};
    a.mesh = &o[0]; a.levels = l1; a.n = 2; b.mesh = &o[0]; b.levels = l2; b.n = 1;
    CHECK(make(&a, nullptr, 0,0,0,0,0,0,0,0,0,0,0) == &a); make(&b, nullptr, 0,0,0,0,0,0,0,0,0,0,0); CHECK(made == 2);

    o[1].outer = &pool; o[2].outer = &other; begin();         // a material of the pool in this world stays, one of a level that has left does not
    CHECK(o[1].low & rootSet && !(o[2].low & rootSet)); end();
    Global<void*>(0x1FFBCA4) = nullptr; begin();              // between two chapters nothing keeps the old one, things of packages stay
    CHECK(!(o[1].low & rootSet) && !(o[2].low & rootSet) && o[0].low & rootSet); end();
    Global<void*>(0x1FFBCA4) = world; o[1].outer = o[2].outer = nullptr;

    o[3].low |= rootSet;                                     // rooted by the game itself: must stay so
    o[4].high = 2;                                           // condemned by the last search: too late, hands off
    begin();
    CHECK(o[0].low & rootSet && o[1].low & rootSet && o[2].low & rootSet && o[3].low & rootSet);
    CHECK(o[4].low == 0x10 && o[5].low == 0x10 && held.size() == 3);
    end();
    for (int i : { 0, 1, 2, 4, 5 }) CHECK(o[i].low == 0x10);
    CHECK(o[3].low == (0x10 | rootSet) && held.empty());

    // An address that is no longer in the table is never touched. Its memory may be gone.
    table[1] = nullptr; begin(); CHECK(!(o[1].low & rootSet) && o[2].low & rootSet); end(); table[1] = &o[1];
    o[2].index = 99; begin(); CHECK(!(o[2].low & rootSet)); end(); o[2].index = 2;

    drop(&a, nullptr); CHECK(deleted == 1 && alive.size() == 1);
    begin(); CHECK(!(o[1].low & rootSet) && o[2].low & rootSet); end();
    drop(&a, nullptr); CHECK(alive.size() == 1);             // unknown data: only the game's own part runs
    drop(&b, nullptr); CHECK(alive.empty()); begin(); CHECK(held.empty()); end();

    // The render thread deletes while the game thread searches.
    static Data many[400]; for (auto& d : many) { d.mesh = &o[5]; make(&d, nullptr, 0,0,0,0,0,0,0,0,0,0,0); }
    std::thread render([&] { for (auto& d : many) { drop(&d, nullptr); d.mesh = (void*)1; } });
    for (int i = 0; i < 2000; ++i) { begin(); end(); }
    render.join(); CHECK(alive.empty() && o[5].low == 0x10);

    // Test runs can watch without helping.
    ub::watchOnly = true; begin = end = nullptr; Ready(); CHECK(!begin && end);
    make(&b, nullptr, 0,0,0,0,0,0,0,0,0,0,0); ub::logged = 0; end(); CHECK(ub::logged >= 1 && o[0].low == 0x10);
    CHECK(ub::last.find("in use") != std::string::npos || ub::last.find("Glass") != std::string::npos);
    ub::watchOnly = false; begin = (Fn)1; end = nullptr; ub::logged = 0; Ready(); CHECK(ub::logged == 1 && !end);   // place taken: leave it
    puts("particle references: ok");
}
