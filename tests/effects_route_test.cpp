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

namespace {
void* slots[7]{};
void** compartment = slots;
int created, timed, attempts;
bool refusePart, refuseFluid;
void* __fastcall MakePart(void*, void*, const CompartmentDesc* d) {
    CHECK(d->type == 1 && d->device == 0xffff0000 && d->grid == 20 && d->scale == 1);
    ++created;
    return refusePart ? nullptr : &compartment;
}
void __fastcall SetTiming(void* part, void*, float step, unsigned limit, int method) {
    CHECK(part == &compartment && step == (float)ub::kStockDt && limit == 4 && method == 0);
    ++timed;
}
void* __fastcall MakeFluid(void*, void*, void* d) {
    ++attempts;
    void* part = ub::At<void*>(d, 0x148);
    return refuseFluid && part == &compartment ? nullptr : part;
}
void Fog() {
    void* vtable[39]{};
    vtable[0x98 / 4] = (void*)MakePart;
    slots[0x18 / 4] = (void*)SetTiming;
    void** scene = vtable;
    alignas(4) char d[0x160]{};
    int stock;
    ub::At<void*>(d, 0x148) = &stock;
    ub::At<unsigned>(d, 0x13C) = 11;
    ub::At<unsigned>(d, 0xB8) = 3;
    ub::At<float>(d, 0x7C) = -.2f;
    auto make = [&](unsigned method) {
        ub::At<unsigned>(d, 0xB4) = method;
        void* result = CreateGlass(&scene, nullptr, d);
        CHECK(ub::At<void*>(d, 0x148) == &stock);
        return result;
    };
    g_thread = GetCurrentThreadId();
    oCreateGlass = (void*)MakeFluid;
    g_async = g_buffered = true;
    CHECK(make(2) == &stock && !created); // ballistic glass
    ub::At<float>(d, 0x7C) = 0;
    CHECK(make(4) == &stock && !created); // suspended dust
    ub::At<float>(d, 0x7C) = -.2f;
    for (unsigned flags : {9u, 15u, 27u}) {
        ub::At<unsigned>(d, 0x13C) = flags;
        CHECK(make(4) == &stock && !created);
    }
    ub::At<unsigned>(d, 0x13C) = 11;
    CHECK(make(4) == &compartment && make(1) == &compartment && created == 1 && timed == 1);
    CHECK(make(2) == &stock && timed == 1);
    refuseFluid = true;
    attempts = 0;
    CHECK(make(4) == &stock && attempts == 2);
    refuseFluid = false;
    BeforeInitScene(); // address reused
    refusePart = true;
    CHECK(make(4) == &stock && created == 2 && timed == 1);
    BeforeInitScene();
    refusePart = false;
    CHECK(make(4) == &compartment && created == 3 && timed == 2);
    g_buffered = g_async = false;
    CHECK(make(4) == &stock);
}
}

int main() {
    DWORD old;
    CHECK(VirtualProtect(g_room, sizeof g_room, PAGE_EXECUTE_READWRITE, &old));
    game::Jump(0xB5B830, (void*)WorldTick);
    alignas(4) char world[0x170]{}, level[0x40]{}, info[0xE00]{};
    char* actors[] = {info};
    ub::Global<char*>(0x1FFBCA4) = world;
    ub::At<char*>(world,0x50) = level;
    ub::At<char**>(level,0x3C) = actors;
    Fog();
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
