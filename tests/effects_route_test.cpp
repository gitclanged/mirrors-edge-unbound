// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
// Exercise the real pre-tick and fixed-world callback routing with a synthetic WorldInfo.
#include "game_image.h"
#include "../src/phys/effects.cpp"
#include "../src/rate/engine62.cpp"

namespace ub {
Module* steps::Find(const char* name) { return !strcmp(name, "EffectsPhysics") ? &effects_module : nullptr; }
bool steps::Stock(bool) { return true; }
bool IsA(const void*,const void*) { return false; }
void* FindObject(const char*,const char*) { return nullptr; }
void PreviewTurn(float,float,double,int&,int&) {}
bool OriginalMouseSmoothing(bool) { return false; }
void MouseWorldMode(bool) {}
void AnalogWorldMode(bool) {}
}
namespace engine62::scene {
void Begin(void*,void*) {}
void Finish(bool) {}
void Clear(bool) {}
void Submit(const View&,const View&,const View&,float) {}
void __fastcall ParticleCopy(void*,void*) {}
void __fastcall Primitive(void*,void*,void*) {}
void __fastcall Light(void*,void*,void*) {}
void __fastcall SkinGPU(void*,void*,int,void*,void*) {}
void __fastcall SkinCPU(void*,void*,int,void*,void*) {}
}
void step_trace::Picture(float,float,int,float,bool,const engine62::View&,int,int,void*,void*,double) {}
static int ticks;
static void __fastcall WorldTick(void*,void*,int,float) { ++ticks; }

int main() {
    DWORD old;
    CHECK(VirtualProtect(g_room, sizeof g_room, PAGE_EXECUTE_READWRITE, &old));
    game::Jump(0xB5B830, (void*)WorldTick);
    alignas(4) char world[0x170]{}, level[0x40]{}, info[0xE00]{};
    char* actors[] = {info};
    ub::Global<char*>(0x1FFBCA4) = world;
    ub::At<char*>(world,0x50) = level;
    ub::At<char**>(level,0x3C) = actors;
    auto& timing = ub::At<Timing>(info,kTimings + 2*sizeof(Timing));
    timing = {0,.02f,1};
    g_buffered = false;
    g_rate = 125;
    ub::At<float>(info,0xC40) = .001f; // the previous frame
    effects_module.preTick(.025f);
    const int slow = timing.maxSteps;
    ub::At<float>(info,0xC40) = .025f;
    effects_module.preTick(.001f);
    const int fast = timing.maxSteps;
    g_rate = 0;
    ub::At<float>(info,0xC40) = .001f;
    effects_module.preTick(.06f);
    const float capacity = timing.maxSteps * timing.step;

    g_rate = 125;
    g_due = 0;
    engine62::RouteSteps(true);
    CHECK(!effects_module.preTick);
    engine62::Clock clock;
    int idle = 0, wrong = 0;
    float expected = 0;
    for (int i = 0; i < 1000; ++i) {
        const auto batch = clock.advance(.001);
        const float before = g_due;
        for (int j = 0; j < batch.count; ++j) {
            ub::Shared().inStep = true;
            engine62::Simulate(world,2,float(batch.interval));
            ub::Shared().inStep = false;
            if (timing.maxSteps != StepsDue(expected, float(batch.interval), g_rate)) ++wrong;
        }
        if (!batch.count) { CHECK(before == g_due); ++idle; }
    }
    engine62::RouteSteps(false);
    CHECK(effects_module.preTick == PreTick);
    printf("slow/fast %d/%d, variable budget %.3f, world %d, idle %d, wrong %d\n",
           slow,fast,capacity,ticks,idle,wrong);
    CHECK(slow == 3 && fast == 1 && capacity >= .06f);
    CHECK(ticks == 62 && idle == 938 && !wrong);
}
