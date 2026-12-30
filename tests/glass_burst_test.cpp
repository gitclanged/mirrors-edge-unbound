// Exercise the test-only glass source without a running game. The flyby
// disables movement, and real gunfire can fall outside the camera shot.
#include "../src/core/script.h"
#include <initializer_list>
#include <cstdio>
#include <cstring>
#include "../src/phys/effects.cpp"
void __fastcall engine62::scene::Primitive(void*, void*, void*) {}

namespace {
char fake_world[128], fake_level[128], fake_info[4096], fake_pawn[512], spawn[256];
char *worldPtr = fake_world, *actor = fake_info;
uintptr_t methods[64], *fake_pool = methods;
const char* at = "27.5,2645,9588,7940";
bool loaded, flyby, rapid;
int count, failures;
double dt, particleTime, allowance;
void __fastcall Emit(void*, void*, void* fn, void* args, void*) {
    const double due = 27.5 + count * (rapid ? .03125 : .125);
    const double late = ub::At<float>(fake_info, 0xC34) - due;
    if (!loaded || fn != spawn || late < 0 || late > dt + .00001 ||
        particleTime < due - allowance - .00001 || particleTime > due + dt + .00001 ||
        ub::At<float>(args, 4) != 2645 || ub::At<float>(args, 8) != 9588 || ub::At<float>(args, 12) != 7940) ++failures;
    ub::At<void*>(args, 32) = fake_pawn;
    ++count;
}
}
namespace ub {
template<class T> T& FakeGlobal(uintptr_t address) {
    if (address != 0x1FFBCA4) ++failures;
    return *reinterpret_cast<T*>(&worldPtr);
}
bool LevelReady(bool allowBlocked) { return loaded && (allowBlocked || !flyby); }
bool CfgBool(const char*, const char* key, bool fallback) { return !strcmp(key, "CheckFlyby") ? flyby : fallback; }
void CfgStr(const char*, const char* key, const char* def, char* out, size_t cap) {
    strcpy_s(out, cap, !strcmp(key, "Glass") ? (rapid ? "12,0.03125" : "12,0.125") : !strcmp(key, "GlassAt") ? at : def);
}
bool IsA(const void*, const void*) { return true; }
void* FindObject(const char*, const char*) { return spawn; }
void EachObject(void (*)(void*, void*), void*) {}
}
#define Global FakeGlobal
#define Early GlassEarly
#include "../src/harness/glass.cpp"
#undef Early
#undef Global

int main() {
    using ub::At;
    At<char*>(fake_world, 0x50) = fake_level;
    At<char**>(fake_level, 0x3C) = &actor;
    At<void*>(fake_info, 0xD90) = &fake_pool;
    At<void*>(fake_info, 0xCE4) = fake_pawn;
    At<WORD>(spawn, 0xA4) = 32;
    methods[0xF4 / 4] = uintptr_t(Emit);
    flyby = true;
    for (int hz : {30, 50, 59, 60, 61, 62, 75, 90, 100, 120, 144, 165, 240, 500, 1000, 2000})
    for (float rate : {0.f, 62.f, 125.f, 250.f}) for (bool jump : {false, true}) {
        rapid = jump;
        count = 0;
        g_effect = spawn;
        g_begun = loaded = false;
        GlassEarly();
        At<float>(fake_info, 0xC34) = 28;
        PostTick(0);
        if (count) ++failures;
        loaded = true;
        double now = 27;
        float kept = 0;
        particleTime = now;
        allowance = rate ? 1 / rate : 0;
        for (int i = 0; now < 30; ++i) {
            dt = jump && i % 7 == 4 ? .087 : 1.0 / hz;
            now += dt;
            particleTime += Whole(kept, float(dt), rate);
            At<float>(fake_info, 0xC34) = float(now);
            PostTick(float(dt));
        }
        if (count != 12) ++failures;
    }
    printf("timed glass in a loaded flyby: %d failures\n", failures);
    return failures != 0;
}
