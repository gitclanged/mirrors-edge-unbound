// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#include "../src/rate/exact_clock.cpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
// The real VM += handler reads its two operands through the script dispatcher.
struct Operands { float* address; float amount; };
void __fastcall Left(Operands* p, void*, ub::Frame*, void*) { ub::Global<float*>(0x2018724) = p->address; }
void __fastcall Right(Operands* p, void*, ub::Frame*, float* result) { *result = p->amount; }
void Add(float& value, float amount) {
    Operands operands{&value, amount};
    uint8_t code[]{0,1,0,0};
    ub::Frame f{nullptr,nullptr,&operands,code,nullptr};
    float out;
    ((void(__thiscall*)(void*, ub::Frame*, float*))0x1142FB0)(&operands,&f,&out);
    CHECK(out == value);
}

struct Data { float seconds, metres; } display;
struct Controller { float* pawn; } controller;
struct Game { Data* data; Controller* pc; } level{&display,&controller};
float velocity = 800;
bool counting = true, fixed;
void Step(float dt) {
    ub::Frame frame{};
    frame.locals = (uint8_t*)&dt;
    ub::ScriptCall tick{&level,frame,nullptr,false};
    Tick(tick);
    CHECK(tick.done && !pending);
}
void Replay(const std::vector<double>& intervals) {
    double wall = 0;
    unsigned n = 0;
    float seconds = 0, metres = 0;
    display = {};
    while (wall < 600.-1e-7) {
        double elapsed = std::min(600.-wall, intervals[n++ % intervals.size()]);
        float dt = float(elapsed);
        Add(seconds,dt);
        Add(metres,800.f*dt*.01f);
        Step(dt);
        wall += elapsed;
    }
    printf("%u frames, %.3f FPS, %.9f -> %.9f s, %.6f -> %.6f m\n",
           n,n/wall,seconds,display.seconds,metres,display.metres);
    CHECK(std::abs(display.seconds-600.)<.0001 && std::abs(display.metres-4800.)<.001);
}
}
namespace ub {
void* FindObject(const char*,const char*) { return nullptr; }
int FieldOffset(void*,const char*) { return -1; }
bool HookScript(const char*, ScriptHandler) { return true; }
void ScriptCall::original() {
    done = true;
    if (result) { *(int*)result = counting; return; }
    int allow = 0;
    ScriptCall test{self,f,&allow,false};
    Gate(test);
    if (allow && level.data) {
        Add(level.data->seconds,local<float>(0));
        if (controller.pawn) Add(level.data->metres,*controller.pawn*local<float>(0)*.01f);
    }
}
}
int main(int argc, char** argv) {
    game::Load();
    ub::Global<void*>(0x20504E0) = (void*)Left;
    ub::Global<void*>(0x20504E4) = (void*)Right;
    controllerOffset = offsetof(Game,pc);
    distanceOffset = offsetof(Data,metres);
    original62 = [] { return fixed; };
    controller.pawn = &velocity;
    CHECK(Set(true));
    for (int hz : {30,62,144,500,1000,4096}) Replay({1./hz});
    if (argc > 1) {
        FILE* fp = fopen(argv[1],"r");
        CHECK(fp);
        double dt;
        std::vector<double> times;
        while (fscanf(fp,"%lf",&dt)==1) { CHECK(dt>0); times.push_back(dt); }
        fclose(fp);
        CHECK(!times.empty());
        Replay(times);
    }
    counting = false;
    Data saved = display;
    Step(1);
    CHECK(display.seconds==saved.seconds && display.metres==saved.metres);
    counting = true;
    controller.pawn = nullptr;
    display.seconds = 1024;
    for (int i=0; i<100; ++i) Step(.00001f);
    CHECK(display.seconds==float(1024.001) && display.metres==saved.metres);
    for (bool original : {true,false}) {
        fixed = original;
        CHECK(Set(original));
        display = {1024,0};
        for (int i=0; i<100; ++i) Step(.00001f);
        CHECK(display.seconds==1024);
    }
    CHECK(Set(true));
    display = {};
    controller.pawn = &velocity;
    Step(.25f);
    CHECK(display.seconds==.25f && display.metres==2);
}
