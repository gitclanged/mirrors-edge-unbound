// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#include "../src/rate/camera_motion.cpp"

namespace ub {
void* FindObject(const char*,const char*) { return nullptr; }
int FieldOffset(void*,const char*) { return -1; }
bool PatchCall(uintptr_t address, uintptr_t expected, void* fn, const char*) {
    if (address + 5 + Global<uint32_t>(address+1) != expected) return false;
    game::Call(address,fn);
    return true;
}
}
int main() {
    game::Load();
    char pawn[2]{1,0};
    movement = 0;
    animation = 1;
    for (int p=0; p<=100; p+=25) {
        CHECK(Set(p));
        Rotation r{400,-800,65532};
        Reduce(pawn,r);
        CHECK(r.pitch==4*p && r.yaw==-8*p && r.roll==(p==100 ? 65532 : -p/25));
    }
    CHECK(site + 5 + ub::Global<uint32_t>(site+1) == target);
    for (int p : {0,25}) {
        CHECK(Set(p));
        for (int i=0;i<2;++i) for (int state : {1,11,2,1}) {
            pawn[i]=char(state);
            Rotation r{400,-800,65532};
            Reduce(pawn,r);
            CHECK(r.pitch==4*p && r.yaw==-8*p && r.roll==-p/25);
        }
    }
    CHECK(Set(0));
    for (int i=0;i<2;++i) for (int state : {72,77,91,24,25,50,74,93}) {
        pawn[i]=char(state);
        Rotation r{30000,65535,-32000};
        Reduce(pawn,r);
        CHECK(r.pitch==30000 && r.yaw==65535 && r.roll==-32000);
        pawn[i]=1;
    }
    original62 = [] { return true; };
    Rotation r{400,-800,42};
    Reduce(pawn,r);
    CHECK(r.pitch==400 && r.yaw==-800 && r.roll==42);
    CHECK(Set(100));
    ub::Global<uint8_t>(site+1) ^= 1;
    CHECK(!Set(50) && percent==100);
    puts("Animation scaling, wrapped angles, protected moves, Original 62 and rollback passed");
}
